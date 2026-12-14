#include "../desktop/mf_camera_pipe.h"
#include <iostream>
int main(){
    DWORD session=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!session){
        std::cout<<"Interactive session unavailable; pipe runtime smoke skipped\n";return 0;
    }
    for(bool high:{false,true}){
    MfCameraPipe pipe;
    if(!pipe.start(high))return 1;
    const DWORD bytes=high?camrelay_pipe::highBytes:camrelay_pipe::bytes;
    const DWORD width=high?camrelay_pipe::highWidth:camrelay_pipe::width;
    std::vector<BYTE> src(bytes,123),dst(bytes);
    pipe.push(src.data(),width*4);
    bool ok=false;
    for(int i=0;i<20&&!ok;++i){ok=camrelay_pipe::read(session,dst.data(),DWORD(dst.size()));if(!ok)Sleep(20);}
    if(!ok||src!=dst)return 2;
    const DWORD other=high?camrelay_pipe::bytes:camrelay_pipe::highBytes;
    std::vector<BYTE> resized(other),scratch;
    ok=false;
    for(int i=0;i<20&&!ok;++i){ok=camrelay_pipe::readNegotiated(session,resized.data(),other,scratch);if(!ok)Sleep(20);}
    if(!ok||std::any_of(resized.begin(),resized.end(),[](BYTE b){return b!=123;}))return 5;
    pipe.clear();
    ok=false;
    for(int i=0;i<20&&!ok;++i){ok=camrelay_pipe::read(session,dst.data(),DWORD(dst.size()));if(!ok)Sleep(20);}
    if(!ok||std::any_of(dst.begin(),dst.end(),[](BYTE b){return b!=0;}))return 3;
    pipe.stop();
    if(camrelay_pipe::read(session,dst.data(),DWORD(dst.size())))return 4;
    }
    std::cout<<"720p and 1080p session frame pipe, clear, teardown passed\n";
}
