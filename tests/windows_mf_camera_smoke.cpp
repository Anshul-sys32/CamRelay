#include "../desktop/mf_camera_pipe.h"
#include <iostream>
int main(){
    // These protocol/copy tests also run on Session 0 CI workers.
    camrelay_pipe::Request request;request.session=1;request.route=camrelay_pipe::routeClient;
    request.w=1280;request.h=720;request.fps=30;request.format=camrelay_pipe::fmtRgb;
    if(!camrelay_pipe::valid(request,1)||camrelay_pipe::valid(request,2))return 10;
    request.fps=60;if(camrelay_pipe::valid(request,1))return 11;
    // Reproduce the observed service-side ERROR_ACCESS_DENIED without
    // requiring a real Frame Server service in CI.
    const auto fallback=camrelay_pipe::deferredRoute(6440,ERROR_ACCESS_DENIED,0,1);
    if(fallback.session!=1||fallback.method!=camrelay_pipe::routeDeferred||fallback.clientPid!=6440||
        fallback.resolveError!=ERROR_ACCESS_DENIED)return 15;
    if(camrelay_pipe::deferredRoute(6440,ERROR_INVALID_PARAMETER,0,1).session||
       camrelay_pipe::deferredRoute(6440,ERROR_ACCESS_DENIED,2,1).session||
       camrelay_pipe::deferredRoute(6440,ERROR_ACCESS_DENIED,0,0xffffffff).session||
       camrelay_pipe::deferredRoute(0,ERROR_ACCESS_DENIED,0,1).session)return 16;
    if(!camrelay_pipe::deferredAuthorized(0,1,1,6440,true,1)||
       camrelay_pipe::deferredAuthorized(0,1,1,6440,false,1)||
       camrelay_pipe::deferredAuthorized(0,1,1,6440,true,2)||
       camrelay_pipe::deferredAuthorized(2,1,1,6440,true,1)||
       camrelay_pipe::deferredAuthorized(0,1,2,6440,true,1)||
       camrelay_pipe::deferredAuthorized(0,1,1,0,true,1))return 17;
    DWORD selfSession=0,queryError=0,expected=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&expected)||
       !camrelay_pipe::querySession(GetCurrentProcessId(),selfSession,queryError)||selfSession!=expected)return 18;
    camrelay_pipe::Header denied;denied.session=1;denied.error=ERROR_ACCESS_DENIED;
    if(camrelay_pipe::valid(denied,1))return 19;
    std::vector<BYTE> testFrame(camrelay_pipe::bytes,89),padded((1920*4+16)*1080,0);
    if(!camrelay_pipe::copyFrame(testFrame.data(),1280,720,padded.data(),1920,1080,1920*4+16))return 12;
    for(DWORD y=0;y<1080;++y){
        const BYTE* row=padded.data()+size_t(y)*(1920*4+16);
        if(row[0]!=89||row[1920*4-1]!=89||row[1920*4]!=0)return 13;
    }
    if(camrelay_pipe::copyFrame(testFrame.data(),1280,720,padded.data(),1920,1080,100))return 14;
    DWORD session=0;
    if(!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!session){
        std::cout<<"Interactive session unavailable; broker smoke skipped\n";return 0;
    }
    MfCameraPipe broker;
    if(!broker.start(false))return 1;
    camrelay_pipe::Reader reader;camrelay_pipe::Route route{session,camrelay_pipe::routeOwn};
    auto check=[&](DWORD w,DWORD h,BYTE value,bool fresh){
        const DWORD stride=w*4+16,capacity=stride*h;
        std::vector<BYTE> dst(capacity);
        bool ok=false;
        for(int i=0;i<20&&!ok;++i){
            ok=reader.read(route,w,h,stride,capacity,w==1280?30:60,camrelay_pipe::fmtRgb,dst.data());if(!ok)Sleep(10);
        }
        if(!ok||reader.fresh!=fresh)return false;
        for(DWORD y=0;y<h;++y)for(DWORD x=0;x<w*4;++x)if(dst[size_t(y)*stride+x]!=value)return false;
        reader.report(camrelay_pipe::resultDelivered);
        return true;
    };
    std::vector<BYTE> low(camrelay_pipe::bytes,123),high(camrelay_pipe::highBytes,231);
    broker.push(low.data(),1280*4,1280,720);
    if(!check(1280,720,123,true)||!check(1920,1080,123,true))return 2;
    // Change input quality with the same live broker and reader.
    broker.push(high.data(),1920*4,1920,1080);
    if(!check(1920,1080,231,true)||!check(1280,720,231,true))return 3;
    broker.clear();if(!check(1280,720,0,false))return 4;
    const auto stats=broker.snapshot();
    if(stats.published!=2||stats.connections<5||stats.requests<5||stats.delivered<4||stats.freshDelivered<4)return 5;
    broker.stop();
    std::vector<BYTE> dst(camrelay_pipe::bytes);
    if(reader.read(route,1280,720,5120,DWORD(dst.size()),30,camrelay_pipe::fmtRgb,dst.data()))return 6;
    std::cout<<"Same broker: both formats, padded stride, runtime quality, clear, diagnostics and teardown passed\n";
    return 0;
}
