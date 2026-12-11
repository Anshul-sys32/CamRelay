#include "../desktop/mf_camera_pipe.h"
#include <iostream>
int main(){
    DWORD session=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!session){
        std::cout<<"Interactive session unavailable; pipe runtime smoke skipped\n";return 0;
    }
    MfCameraPipe pipe;
    if(!pipe.start())return 1;
    std::vector<BYTE> src(camrelay_pipe::bytes,123),dst(camrelay_pipe::bytes);
    pipe.push(src.data(),camrelay_pipe::width*4);
    bool ok=false;
    for(int i=0;i<20&&!ok;++i){ok=camrelay_pipe::read(session,dst.data(),DWORD(dst.size()));if(!ok)Sleep(20);}
    if(!ok||src!=dst)return 2;
    pipe.clear();
    ok=false;
    for(int i=0;i<20&&!ok;++i){ok=camrelay_pipe::read(session,dst.data(),DWORD(dst.size()));if(!ok)Sleep(20);}
    if(!ok||std::any_of(dst.begin(),dst.end(),[](BYTE b){return b!=0;}))return 3;
    pipe.stop();
    if(camrelay_pipe::read(session,dst.data(),DWORD(dst.size())))return 4;
    std::cout<<"Session frame pipe, clear, teardown passed\n";
}
