#pragma once
#include "../native/windows/camrelay_pipe.h"
#include <sddl.h>
#include <vector>
#include <mutex>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cstring>

// Outbound-only, local, session-scoped pipe. Only current user, LocalService
// and SYSTEM can read; remote connections are refused. No media on disk.
class MfCameraPipe {
    HANDLE pipe=INVALID_HANDLE_VALUE, stopEvent=nullptr;
    std::thread worker;
    std::mutex gate;
    DWORD frameWidth=camrelay_pipe::width,frameHeight=camrelay_pipe::height,frameBytes=camrelay_pipe::bytes;
    std::vector<BYTE> latest=std::vector<BYTE>(camrelay_pipe::bytes,0);
    std::chrono::steady_clock::time_point updated{};
    bool wait(OVERLAPPED& io,DWORD timeout,DWORD& n) {
        HANDLE handles[]={stopEvent,io.hEvent};
        if(WaitForMultipleObjects(2,handles,FALSE,timeout)==WAIT_OBJECT_0+1)
            return GetOverlappedResult(pipe,&io,&n,FALSE)!=FALSE;
        CancelIoEx(pipe,&io); GetOverlappedResult(pipe,&io,&n,TRUE); return false;
    }
    void run() {
        HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!event) return;
        std::vector<BYTE> snapshot(frameBytes);
        while(WaitForSingleObject(stopEvent,0)!=WAIT_OBJECT_0) {
            OVERLAPPED io{}; io.hEvent=event; ResetEvent(event);
            BOOL connected=ConnectNamedPipe(pipe,&io);
            if(!connected) {
                const auto err=GetLastError();
                if(err==ERROR_PIPE_CONNECTED) connected=TRUE;
                else if(err==ERROR_IO_PENDING) { DWORD n=0; connected=wait(io,INFINITE,n); }
            }
            if(connected&&WaitForSingleObject(stopEvent,0)!=WAIT_OBJECT_0) {
                { std::lock_guard<std::mutex> lock(gate);
                  if(std::chrono::steady_clock::now()-updated<=std::chrono::seconds(2)) snapshot=latest;
                  else std::fill(snapshot.begin(),snapshot.end(),0); }
                OVERLAPPED write{}; write.hEvent=event; ResetEvent(event); DWORD n=0;
                if(!WriteFile(pipe,snapshot.data(),DWORD(snapshot.size()),&n,&write)&&GetLastError()==ERROR_IO_PENDING)
                    wait(write,100,n);
                // Wait for the client to consume bytes without unbounded FlushFileBuffers.
                // A successful read is acknowledged by client close; disconnect only
                // after a bounded drain interval or application stop.
                WaitForSingleObject(stopEvent,10);
            }
            DisconnectNamedPipe(pipe);
            if(!connected&&WaitForSingleObject(stopEvent,10)==WAIT_OBJECT_0) break;
        }
        CloseHandle(event);
    }
public:
    ~MfCameraPipe(){stop();}
    bool start(bool high=false) {
        stop();
        frameWidth=high?camrelay_pipe::highWidth:camrelay_pipe::width;
        frameHeight=high?camrelay_pipe::highHeight:camrelay_pipe::height;
        frameBytes=frameWidth*frameHeight*4;
        latest.assign(frameBytes,0);
        DWORD session=0; if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!session) return false;
        HANDLE token=nullptr; DWORD n=0;
        if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) return false;
        GetTokenInformation(token,TokenUser,nullptr,0,&n);
        if(!n){CloseHandle(token);return false;}
        std::vector<BYTE> data(n);
        BOOL ok=GetTokenInformation(token,TokenUser,data.data(),n,&n); CloseHandle(token);
        LPWSTR sid=nullptr;
        if(!ok||!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid)) return false;
        std::wstring sddl=L"D:P(A;;GA;;;SY)(A;;GR;;;LS)(A;;GA;;;"+std::wstring(sid)+L")";
        LocalFree(sid);
        PSECURITY_DESCRIPTOR sd=nullptr;
        if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr)) return false;
        SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
        pipe=CreateNamedPipeW(camrelay_pipe::name(session,frameBytes).c_str(),
            PIPE_ACCESS_OUTBOUND|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,65536,0,100,&sa);
        LocalFree(sd);
        if(pipe==INVALID_HANDLE_VALUE) return false;
        stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!stopEvent){CloseHandle(pipe);pipe=INVALID_HANDLE_VALUE;return false;}
        try {worker=std::thread([this]{run();});} catch(...) {stop();return false;}
        return true;
    }
    void clear(){std::lock_guard<std::mutex> lock(gate);std::fill(latest.begin(),latest.end(),0);updated={};}
    void push(const BYTE* src,DWORD stride) {
        if(!src||stride<frameWidth*4)return;
        std::lock_guard<std::mutex> lock(gate);
        for(DWORD y=0;y<frameHeight;++y)
            memcpy(latest.data()+y*frameWidth*4,src+y*stride,frameWidth*4);
        updated=std::chrono::steady_clock::now();
    }
    void stop() {
        clear();
        if(stopEvent)SetEvent(stopEvent);
        if(worker.joinable())worker.join();
        if(pipe!=INVALID_HANDLE_VALUE){CloseHandle(pipe);pipe=INVALID_HANDLE_VALUE;}
        if(stopEvent){CloseHandle(stopEvent);stopEvent=nullptr;}
    }
};
