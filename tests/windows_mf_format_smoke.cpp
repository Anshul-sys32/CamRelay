#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wrl/client.h>
#include <iostream>
using Microsoft::WRL::ComPtr;
static HRESULT check(const wchar_t* id,UINT32 width,UINT32 height,UINT32 fps){
    CLSID clsid{};HRESULT hr=CLSIDFromString(id,&clsid);if(FAILED(hr))return hr;
    ComPtr<IMFActivate> activate;
    hr=CoCreateInstance(clsid,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&activate));if(FAILED(hr))return hr;
    ComPtr<IMFMediaSource> source;
    hr=activate->ActivateObject(IID_PPV_ARGS(&source));if(FAILED(hr))return hr;
    hr=[&]()->HRESULT{
        ComPtr<IMFPresentationDescriptor> pd;
        auto h=source->CreatePresentationDescriptor(&pd);if(FAILED(h))return h;
        BOOL selected=FALSE;ComPtr<IMFStreamDescriptor> stream;
        h=pd->GetStreamDescriptorByIndex(0,&selected,&stream);if(FAILED(h))return h;
        ComPtr<IMFMediaTypeHandler> handler;
        h=stream->GetMediaTypeHandler(&handler);if(FAILED(h))return h;
        DWORD count=0;h=handler->GetMediaTypeCount(&count);if(FAILED(h)||count!=2)return E_FAIL;
        bool rgb=false,nv12=false;
        for(DWORD i=0;i<count;++i){
            ComPtr<IMFMediaType> type;
            h=handler->GetMediaTypeByIndex(i,&type);if(FAILED(h))return h;
            UINT32 w=0,ht=0,n=0,d=0;GUID subtype{};
            if(FAILED(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&ht))||
               FAILED(MFGetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,&n,&d))||
               FAILED(type->GetGUID(MF_MT_SUBTYPE,&subtype)))return E_FAIL;
            if(w!=width||ht!=height||n!=fps||d!=1)return E_FAIL;
            rgb|=subtype==MFVideoFormat_RGB32;nv12|=subtype==MFVideoFormat_NV12;
        }
        return rgb&&nv12?S_OK:E_FAIL;
    }();
    source->Shutdown();activate->ShutdownObject();
    return hr;
}
int main(){
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 1;
    hr=MFStartup(MF_VERSION);
    if(SUCCEEDED(hr)){
        hr=check(L"{D06172CE-4D47-45AD-8E50-7C59C0DA55AB}",1280,720,30);
        if(SUCCEEDED(hr))hr=check(L"{D06172CE-4D47-45AD-8E50-7C59C0DA55AC}",1920,1080,60);
        MFShutdown();
    }
    CoUninitialize();
    if(FAILED(hr)){std::cerr<<"Native format smoke failed: 0x"<<std::hex<<static_cast<unsigned long>(hr)<<"\n";return 1;}
    std::cout<<"Native RGB32 and NV12 720p30/1080p60 formats passed\n";return 0;
}
