#pragma once
#include "../native/windows/camrelay_pipe.h"
#include <sddl.h>
#include <mutex>
#include <thread>
#include <algorithm>
#include <atomic>

// One resolution-independent broker for the current user session. No Global
// section privilege, no unrestricted ACL, no video on disk, no remote clients.
class MfCameraPipe {
public:
    struct Stats{
        DWORD session=0,route=0,clientPid=0,clientSession=0,w=0,h=0,fps=0,format=0;
        DWORD error=0,sourceError=0,sourceResult=0;
        ULONGLONG published=0,connections=0,requests=0,transferred=0,delivered=0,freshDelivered=0,lastRequest=0,lastFrame=0;
    };
private:
    HANDLE pipe=INVALID_HANDLE_VALUE,stopEvent=nullptr;
    std::thread worker;
    mutable std::mutex gate,statsGate;
    std::vector<BYTE> latest=std::vector<BYTE>(camrelay_pipe::highBytes,0);
    camrelay_pipe::Header head;
    Stats stats;
    DWORD session=0;
    void error(DWORD e){std::lock_guard<std::mutex> lock(statsGate);stats.error=e;}
    bool connectClient(){
        HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!event){error(GetLastError());return false;}
        OVERLAPPED io{};io.hEvent=event;
        BOOL ok=ConnectNamedPipe(pipe,&io);
        DWORD e=ok?ERROR_SUCCESS:GetLastError();
        if(e==ERROR_PIPE_CONNECTED)ok=TRUE;
        else if(e==ERROR_IO_PENDING){
            HANDLE handles[]={stopEvent,event};
            if(WaitForMultipleObjects(2,handles,FALSE,INFINITE)==WAIT_OBJECT_0+1){
                DWORD n=0;ok=GetOverlappedResult(pipe,&io,&n,FALSE);e=ok?0:GetLastError();
            }else{CancelIoEx(pipe,&io);DWORD n=0;GetOverlappedResult(pipe,&io,&n,TRUE);ok=FALSE;e=ERROR_OPERATION_ABORTED;}
        }
        CloseHandle(event);
        if(!ok&&e!=ERROR_OPERATION_ABORTED)error(e);
        return ok!=FALSE;
    }
    void run(){
        std::vector<BYTE> snapshot(camrelay_pipe::highBytes);
        while(WaitForSingleObject(stopEvent,0)!=WAIT_OBJECT_0){
            if(!connectClient()){
                DisconnectNamedPipe(pipe);
                if(WaitForSingleObject(stopEvent,5)==WAIT_OBJECT_0)break;
                continue;
            }
            ULONG pid=0,clientSession=0xffffffff;DWORD e=0;
            camrelay_pipe::Request request;
            const auto deadline=GetTickCount64()+100;
            // Session information comes from the connected pipe itself, not
            // process handles across Windows service security boundaries.
            GetNamedPipeClientProcessId(pipe,&pid); // diagnostics only
            const bool queried=GetNamedPipeClientSessionId(pipe,&clientSession)!=FALSE;
            const DWORD sessionError=queried?ERROR_SUCCESS:GetLastError();
            const bool authorized=queried&&(clientSession==0||clientSession==session);
            {
                std::lock_guard<std::mutex> lock(statsGate);
                stats.connections++;stats.clientPid=pid;stats.clientSession=clientSession;
            }
            const bool requestRead=authorized&&camrelay_pipe::transfer(pipe,false,&request,sizeof(request),deadline,stopEvent,&e);
            const bool requestValid=requestRead&&camrelay_pipe::valid(request,session)&&
                (request.route!=camrelay_pipe::routeConsole||clientSession==0);
            bool routeVerified=requestValid;
            if(requestValid&&request.route==camrelay_pipe::routeDeferred){
                DWORD actual=0,queryError=0;
                // The desktop broker runs under the interactive user, unlike
                // Frame Server. Resolve here; do not send video if it cannot
                // establish the client's session or if the session differs.
                const bool resolved=clientSession==0&&camrelay_pipe::querySession(request.activationPid,actual,queryError);
                routeVerified=camrelay_pipe::deferredAuthorized(clientSession,session,WTSGetActiveConsoleSessionId(),
                    request.activationPid,resolved,actual);
                if(!routeVerified)e=queryError?queryError:ERROR_ACCESS_DENIED;
            }
            if(routeVerified){
                {
                    std::lock_guard<std::mutex> lock(statsGate);
                    stats.requests++;stats.lastRequest=GetTickCount64();stats.clientPid=pid;stats.clientSession=clientSession;
                    stats.route=request.route;stats.w=request.w;stats.h=request.h;stats.fps=request.fps;stats.format=request.format;
                    stats.sourceResult=request.previousResult;stats.sourceError=request.previousError;
                    if(request.previousResult==camrelay_pipe::resultDelivered){stats.delivered++;if(request.previousFresh)stats.freshDelivered++;}
                }
                camrelay_pipe::Header current;
                {
                    std::lock_guard<std::mutex> lock(gate);
                    current=head;
                    current.fresh=head.fresh&&GetTickCount64()-head.tick<=2000;
                    if(current.fresh)std::memcpy(snapshot.data(),latest.data(),current.size);
                    else std::fill_n(snapshot.data(),current.size,BYTE(0));
                }
                if(camrelay_pipe::transfer(pipe,true,&current,sizeof(current),deadline,stopEvent,&e)&&
                   camrelay_pipe::transfer(pipe,true,snapshot.data(),current.size,deadline,stopEvent,&e)){
                    {std::lock_guard<std::mutex> lock(statsGate);stats.transferred++;stats.error=0;}
                    // The reader closes after consuming the packet. Briefly wait for
                    // peer close without an unbounded FlushFileBuffers call.
                    char ignored=0;DWORD unused=0;
                    camrelay_pipe::transfer(pipe,false,&ignored,1,GetTickCount64()+5,stopEvent,&unused);
                }else error(e);
            }else{
                const DWORD failure=authorized?(e?e:ERROR_INVALID_DATA):(sessionError?sessionError:ERROR_ACCESS_DENIED);
                error(failure);
                // Return only a bounded status packet; never return frame bytes
                // on a rejected route. The source fallback reports the error.
                if(requestRead){
                    camrelay_pipe::Header rejected;
                    rejected.session=session;rejected.error=failure;
                    DWORD ignored=0;
                    camrelay_pipe::transfer(pipe,true,&rejected,sizeof(rejected),GetTickCount64()+30,stopEvent,&ignored);
                    char unused=0;
                    camrelay_pipe::transfer(pipe,false,&unused,1,GetTickCount64()+5,stopEvent,&ignored);
                }
            }
            DisconnectNamedPipe(pipe);
        }
    }
public:
    ~MfCameraPipe(){stop();}
    Stats snapshot()const{std::lock_guard<std::mutex> lock(statsGate);return stats;}
    bool start(bool high=false){
        stop();
        if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!camrelay_pipe::validSession(session)){error(ERROR_NO_SUCH_LOGON_SESSION);return false;}
        {std::lock_guard<std::mutex> lock(statsGate);stats={};stats.session=session;}
        {std::lock_guard<std::mutex> lock(gate);head={};head.session=session;head.w=high?1920:1280;head.h=high?1080:720;head.size=head.w*head.h*4;}
        HANDLE token=nullptr;DWORD n=0;
        if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)){error(GetLastError());return false;}
        GetTokenInformation(token,TokenUser,nullptr,0,&n);
        if(!n){error(GetLastError());CloseHandle(token);return false;}
        std::vector<BYTE> data(n);
        BOOL ok=GetTokenInformation(token,TokenUser,data.data(),n,&n);CloseHandle(token);
        LPWSTR sid=nullptr;
        if(!ok||!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid)){error(GetLastError());return false;}
        // LocalService / SYSTEM and this user may open the existing duplex pipe.
        // Explicit data rights omit FILE_CREATE_PIPE_INSTANCE for LocalService.
        std::wstring sddl=L"D:P(A;;GA;;;SY)(A;;0x00120083;;;LS)(A;;GA;;;"+std::wstring(sid)+L")";
        LocalFree(sid);
        PSECURITY_DESCRIPTOR sd=nullptr;
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr)){error(GetLastError());return false;}
        SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
        pipe=CreateNamedPipeW(camrelay_pipe::name(session).c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,65536,65536,100,&sa);
        DWORD e=GetLastError();LocalFree(sd);
        if(pipe==INVALID_HANDLE_VALUE){error(e);return false;}
        stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!stopEvent){error(GetLastError());CloseHandle(pipe);pipe=INVALID_HANDLE_VALUE;return false;}
        try{worker=std::thread([this]{run();});}catch(...){error(ERROR_NOT_ENOUGH_MEMORY);stop();return false;}
        return true;
    }
    void clear(){
        std::lock_guard<std::mutex> lock(gate);head.fresh=0;head.tick=0;std::fill(latest.begin(),latest.end(),0);
    }
    void push(const BYTE* src,DWORD stride,DWORD w,DWORD h){
        if(!src||!camrelay_pipe::dimensions(w,h)||stride<w*4)return;
        const auto tick=GetTickCount64();
        {
            std::lock_guard<std::mutex> lock(gate);
            for(DWORD y=0;y<h;++y)std::memcpy(latest.data()+size_t(y)*w*4,src+size_t(y)*stride,w*4);
            head.w=w;head.h=h;head.size=w*h*4;head.fresh=1;head.tick=tick;head.sequence++;
        }
        {std::lock_guard<std::mutex> lock(statsGate);stats.published++;stats.lastFrame=tick;}
    }
    void stop(){
        clear();
        if(stopEvent)SetEvent(stopEvent);
        if(worker.joinable())worker.join();
        if(pipe!=INVALID_HANDLE_VALUE){CloseHandle(pipe);pipe=INVALID_HANDLE_VALUE;}
        if(stopEvent){CloseHandle(stopEvent);stopEvent=nullptr;}
    }
};
