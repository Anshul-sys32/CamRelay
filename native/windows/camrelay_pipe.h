#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#include <vector>
#include <cstring>
#include <cstdint>

namespace camrelay_pipe {
inline constexpr DWORD width=1280,height=720,bytes=width*height*4;
inline constexpr DWORD highWidth=1920,highHeight=1080,highBytes=highWidth*highHeight*4;
inline constexpr DWORD magic=0x32464D43,version=3;
inline constexpr DWORD routeClient=1,routeOwn=2,routeConsole=3,routeDeferred=4;
inline constexpr DWORD fmtRgb=1,fmtNv12=2;
inline constexpr DWORD resultNone=0,resultDelivered=1,resultReadFailed=2,resultConvertFailed=3,resultQueueFailed=4;
inline const GUID sessionAttribute={0xd06172ce,0x4d47,0x45ad,{0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xaa}};
inline const GUID routeAttribute={0xd06172ce,0x4d47,0x45ad,{0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xad}};
inline bool validSession(DWORD session){return session!=0&&session!=0xffffffff;}
struct Route{DWORD session=0,method=0,clientPid=0,resolveError=0;};
// The standard PID query requires PROCESS_QUERY_INFORMATION. Try the
// narrower token query before asking the interactive broker to verify.
// No privilege enablement or impersonation of an arbitrary process.
inline bool querySession(DWORD pid,DWORD& session,DWORD& error){
    session=0;error=0;
    if(ProcessIdToSessionId(pid,&session))return true;
    error=GetLastError();
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process){error=GetLastError();return false;}
    HANDLE token=nullptr;
    BOOL ok=OpenProcessToken(process,TOKEN_QUERY,&token);
    if(!ok){error=GetLastError();CloseHandle(process);return false;}
    DWORD size=0;
    ok=GetTokenInformation(token,TokenSessionId,&session,sizeof(session),&size);
    error=ok?ERROR_SUCCESS:GetLastError();
    CloseHandle(token);CloseHandle(process);
    return ok!=FALSE;
}
// A denied query does NOT authorize a guessed session. The console is
// merely a candidate broker address; it must verify the actual PID before
// releasing any payload. Never use it for a known different session.
inline Route deferredRoute(DWORD pid,DWORD queryError,DWORD host,DWORD console){
    if(pid&&queryError==ERROR_ACCESS_DENIED&&host==0&&validSession(console))
        return {console,routeDeferred,pid,queryError};
    return {0,0,pid,queryError};
}
inline bool deferredAuthorized(DWORD peerSession,DWORD brokerSession,DWORD console,DWORD pid,bool resolved,DWORD actualSession){
    return peerSession==0&&validSession(brokerSession)&&console==brokerSession&&pid&&resolved&&actualSession==brokerSession;
}
inline Route resolve(DWORD pid){
    DWORD session=0,own=0;
    if(pid){
        DWORD error=0;
        if(!querySession(pid,session,error)){
            DWORD host=0xffffffff;
            if(!ProcessIdToSessionId(GetCurrentProcessId(),&host))host=0xffffffff;
            return deferredRoute(pid,error,host,WTSGetActiveConsoleSessionId());
        }
        if(validSession(session))return {session,routeClient,pid,0};
        if(session!=0)return {0,0,pid,ERROR_NO_SUCH_LOGON_SESSION};
    }
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&own))return {0,0,pid,GetLastError()};
    if(validSession(own))return {own,routeOwn,pid,0};
    if(own!=0)return {0,0,pid,ERROR_NO_SUCH_LOGON_SESSION};
    session=WTSGetActiveConsoleSessionId();
    return validSession(session)?Route{session,routeConsole,pid,0}:Route{0,0,pid,ERROR_NO_SUCH_LOGON_SESSION};
}
inline std::wstring name(DWORD session){
    return L"\\\\.\\pipe\\CamRelay.MF.v3.8E50."+std::to_wstring(session);
}
struct Request{
    DWORD signature=magic,protocol=version,session=0,route=0;
    DWORD w=0,h=0,fps=0,format=0;
    DWORD previousResult=0,previousError=0,previousFresh=0,activationPid=0;
};
struct Header{
    DWORD signature=magic,protocol=version,session=0,w=0,h=0,size=0,fresh=0,error=0;
    ULONGLONG sequence=0,tick=0;
};
static_assert(sizeof(Request)==48&&sizeof(Header)==48,"Frame IPC layout changed");
inline bool dimensions(DWORD w,DWORD h){return (w==width&&h==height)||(w==highWidth&&h==highHeight);}
inline bool valid(const Request& q,DWORD session){
    return q.signature==magic&&q.protocol==version&&q.session==session&&
        (q.route==routeClient||q.route==routeOwn||q.route==routeConsole||q.route==routeDeferred)&&
        ((q.route!=routeConsole&&q.route!=routeDeferred)||WTSGetActiveConsoleSessionId()==session)&&
        (q.route!=routeDeferred||q.activationPid!=0)&&
        dimensions(q.w,q.h)&&q.fps==(q.w==width?30:60)&&
        (q.format==fmtRgb||q.format==fmtNv12)&&q.previousResult<=resultQueueFailed;
}
inline bool valid(const Header& h,DWORD session){
    return h.signature==magic&&h.protocol==version&&h.session==session&&
        h.error==0&&dimensions(h.w,h.h)&&h.size==h.w*h.h*4&&h.fresh<=1;
}
// Bounded overlapped I/O, including cancellation before the stack OVERLAPPED dies.
inline bool transfer(HANDLE pipe,bool write,void* data,DWORD size,ULONGLONG deadline,
                     HANDLE stop=nullptr,DWORD* error=nullptr){
    DWORD failure=ERROR_SUCCESS,total=0;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!event){if(error)*error=GetLastError();return false;}
    while(total<size){
        if(stop&&WaitForSingleObject(stop,0)==WAIT_OBJECT_0){failure=ERROR_OPERATION_ABORTED;break;}
        const auto now=GetTickCount64();
        if(now>=deadline){failure=ERROR_TIMEOUT;break;}
        OVERLAPPED io{};io.hEvent=event;ResetEvent(event);DWORD n=0;
        BYTE* ptr=static_cast<BYTE*>(data)+total;
        BOOL ok=write?WriteFile(pipe,ptr,size-total,&n,&io):ReadFile(pipe,ptr,size-total,&n,&io);
        if(!ok){
            failure=GetLastError();
            if(failure==ERROR_IO_PENDING){
                HANDLE waits[]={event,stop};
                DWORD wait=WaitForMultipleObjects(stop?2:1,waits,FALSE,DWORD(deadline-now));
                if(wait==WAIT_OBJECT_0){
                    ok=GetOverlappedResult(pipe,&io,&n,FALSE);
                    failure=ok?ERROR_SUCCESS:GetLastError();
                }else{
                    CancelIoEx(pipe,&io);GetOverlappedResult(pipe,&io,&n,TRUE);
                    failure=wait==WAIT_TIMEOUT?ERROR_TIMEOUT:ERROR_OPERATION_ABORTED;
                }
            }
        }
        if(!ok||!n){if(failure==ERROR_SUCCESS)failure=ERROR_BROKEN_PIPE;break;}
        failure=ERROR_SUCCESS;total+=n;
    }
    CloseHandle(event);
    if(error)*error=failure;
    return total==size;
}
inline bool copyFrame(const BYTE* src,DWORD sw,DWORD sh,BYTE* dst,DWORD dw,DWORD dh,DWORD stride){
    if(!src||!dst||!dimensions(sw,sh)||!dimensions(dw,dh)||stride<dw*4)return false;
    for(DWORD y=0;y<dh;++y){
        const BYTE* row=src+size_t(y*sh/dh)*sw*4;
        BYTE* output=dst+size_t(y)*stride;
        if(sw==dw)std::memcpy(output,row,dw*4);
        else for(DWORD x=0;x<dw;++x)std::memcpy(output+x*4,row+(x*sw/dw)*4,4);
    }
    return true;
}
class Reader {
    std::vector<BYTE> scratch;
    DWORD previousResult=0,previousError=0,previousFresh=0;
public:
    DWORD lastError=0;
    bool fresh=false;
    void report(DWORD result,DWORD error=0){previousResult=result;previousError=error;previousFresh=fresh?1:0;}
    bool read(Route route,DWORD w,DWORD h,DWORD stride,DWORD capacity,DWORD fps,DWORD format,BYTE* dst){
        fresh=false;lastError=0;
        if(!dst||!dimensions(w,h)||stride<w*4||ULONGLONG(stride)*(h-1)+w*4>capacity){
            lastError=ERROR_INVALID_PARAMETER;report(resultReadFailed,lastError);return false;
        }
        ZeroMemory(dst,capacity);
        if(!validSession(route.session)){lastError=route.resolveError?route.resolveError:ERROR_NO_SUCH_LOGON_SESSION;report(resultReadFailed,lastError);return false;}
        const auto path=name(route.session);
        HANDLE pipe=INVALID_HANDLE_VALUE;
        const auto connectDeadline=GetTickCount64()+20;
        do{
            pipe=CreateFileW(path.c_str(),FILE_READ_DATA|FILE_WRITE_DATA|FILE_READ_ATTRIBUTES|SYNCHRONIZE,0,nullptr,OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
            if(pipe!=INVALID_HANDLE_VALUE)break;
            lastError=GetLastError();
            if(lastError!=ERROR_PIPE_BUSY)break;
            Sleep(1);
        }while(GetTickCount64()<connectDeadline);
        if(pipe==INVALID_HANDLE_VALUE){report(resultReadFailed,lastError);return false;}
        ULONG serverSession=0;
        if(!GetNamedPipeServerSessionId(pipe,&serverSession)){
            lastError=GetLastError();CloseHandle(pipe);report(resultReadFailed,lastError);return false;
        }
        if(serverSession!=route.session){
            CloseHandle(pipe);lastError=ERROR_ACCESS_DENIED;report(resultReadFailed,lastError);return false;
        }
        Request q;q.session=route.session;q.route=route.method;q.w=w;q.h=h;q.fps=fps;q.format=format;
        q.previousResult=previousResult;q.previousError=previousError;q.previousFresh=previousFresh;q.activationPid=route.clientPid;
        Header header;const auto deadline=GetTickCount64()+100;
        bool ok=transfer(pipe,true,&q,sizeof(q),deadline,nullptr,&lastError)&&
            transfer(pipe,false,&header,sizeof(header),deadline,nullptr,&lastError);
        if(ok&&header.signature==magic&&header.protocol==version&&header.session==route.session&&header.error){
            ok=false;lastError=header.error;
        }
        if(ok&&!valid(header,route.session)){ok=false;lastError=ERROR_INVALID_DATA;}
        if(ok){
            try{scratch.resize(header.size);}catch(...){ok=false;lastError=ERROR_NOT_ENOUGH_MEMORY;}
        }
        if(ok)ok=transfer(pipe,false,scratch.data(),header.size,deadline,nullptr,&lastError);
        CloseHandle(pipe);
        if(!ok){report(resultReadFailed,lastError);return false;}
        fresh=header.fresh&&header.tick<=GetTickCount64()&&GetTickCount64()-header.tick<=2000;
        if(fresh&&!copyFrame(scratch.data(),header.w,header.h,dst,w,h,stride)){
            fresh=false;lastError=ERROR_INVALID_DATA;report(resultReadFailed,lastError);return false;
        }
        return true;
    }
};
}
