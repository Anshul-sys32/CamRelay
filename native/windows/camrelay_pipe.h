#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

namespace camrelay_pipe {
inline constexpr DWORD width=1280, height=720, bytes=width*height*4;
inline constexpr DWORD highWidth=1920, highHeight=1080, highBytes=highWidth*highHeight*4;
inline const GUID sessionAttribute={0xd06172ce,0x4d47,0x45ad,{0x8e,0x50,0x7c,0x59,0xc0,0xda,0x55,0xaa}};
inline std::wstring name(DWORD session,DWORD count=bytes) { return L"\\\\.\\pipe\\CamRelay.MF.8E50."+std::to_wstring(session)+(count==highBytes?L".1080p60":L""); }
inline bool read(DWORD session,BYTE* dst,DWORD count) {
    if(!dst||(count!=bytes&&count!=highBytes)) return false;
    ZeroMemory(dst,count);
    if(session==0||session==0xffffffff) return false;
    HANDLE pipe=CreateFileW(name(session,count).c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if(pipe==INVALID_HANDLE_VALUE) return false;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    DWORD total=0; const auto deadline=GetTickCount64()+100;
    if(event) while(total<count) {
        OVERLAPPED io{}; io.hEvent=event; ResetEvent(event);
        DWORD n=0;
        BOOL ok=ReadFile(pipe,dst+total,count-total,&n,&io);
        if(!ok&&GetLastError()==ERROR_IO_PENDING) {
            auto now=GetTickCount64();
            if(WaitForSingleObject(event,now<deadline?DWORD(deadline-now):0)==WAIT_OBJECT_0)
                ok=GetOverlappedResult(pipe,&io,&n,FALSE);
            else { CancelIoEx(pipe,&io); GetOverlappedResult(pipe,&io,&n,TRUE); break; }
        }
        if(!ok||!n) break;
        total+=n;
    }
    if(event) CloseHandle(event); CloseHandle(pipe);
    if(total!=count) { ZeroMemory(dst,count); return false; }
    return true;
}
}
