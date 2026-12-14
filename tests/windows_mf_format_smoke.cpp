#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <wrl/client.h>
#include <iostream>
using Microsoft::WRL::ComPtr;
static HRESULT check(const wchar_t* id){
    CLSID clsid{};HRESULT hr=CLSIDFromString(id,&clsid);if(FAILED(hr))return hr;
    ComPtr<IMFActivate> activate;
    hr=CoCreateInstance(clsid,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&activate));if(FAILED(hr))return hr;
    ComPtr<IMFMediaSource> source;
    hr=activate->ActivateObject(IID_PPV_ARGS(&source));if(FAILED(hr))return hr;
    hr=[&]()->HRESULT{
        ComPtr<IMFPresentationDescriptor> pd;
        auto h=source->CreatePresentationDescriptor(&pd);if(FAILED(h))return h;
        DWORD streamCount=0;h=pd->GetStreamDescriptorCount(&streamCount);if(FAILED(h)||streamCount!=1)return E_FAIL;
        BOOL selected=FALSE;ComPtr<IMFStreamDescriptor> stream;
        h=pd->GetStreamDescriptorByIndex(0,&selected,&stream);if(FAILED(h))return h;
        ComPtr<IMFMediaTypeHandler> handler;
        h=stream->GetMediaTypeHandler(&handler);if(FAILED(h))return h;
        DWORD count=0;h=handler->GetMediaTypeCount(&count);if(FAILED(h)||count!=4)return E_FAIL;
        unsigned found=0;
        for(DWORD i=0;i<count;++i){
            ComPtr<IMFMediaType> type;
            h=handler->GetMediaTypeByIndex(i,&type);if(FAILED(h))return h;
            UINT32 w=0,ht=0,n=0,d=0;GUID subtype{};
            if(FAILED(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&ht))||
               FAILED(MFGetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,&n,&d))||
               FAILED(type->GetGUID(MF_MT_SUBTYPE,&subtype)))return E_FAIL;
            if(d!=1)return E_FAIL;
            const bool low=w==1280&&ht==720&&n==30,high=w==1920&&ht==1080&&n==60;
            if(!low&&!high)return E_FAIL;
            if(subtype!=MFVideoFormat_RGB32&&subtype!=MFVideoFormat_NV12)return E_FAIL;
            const unsigned bit=1u<<((high?2:0)+(subtype==MFVideoFormat_NV12?1:0));
            if(found&bit)return E_FAIL;
            found|=bit;
            h=handler->SetCurrentMediaType(type.Get());if(FAILED(h))return h;
            ComPtr<IMFMediaType> negotiated;h=handler->GetCurrentMediaType(&negotiated);if(FAILED(h))return h;
            DWORD flags=0;if(type->IsEqual(negotiated.Get(),&flags)!=S_OK)return E_FAIL;
        }
        return found==15?S_OK:E_FAIL;
    }();
    source->Shutdown();activate->ShutdownObject();
    return hr;
}
int main(){
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 1;
    hr=MFStartup(MF_VERSION);
    if(SUCCEEDED(hr)){
        hr=check(L"{D06172CE-4D47-45AD-8E50-7C59C0DA55AB}");
        MFShutdown();
    }
    CoUninitialize();
    if(FAILED(hr)){std::cerr<<"Native format smoke failed: 0x"<<std::hex<<static_cast<unsigned long>(hr)<<"\n";return 1;}
    std::cout<<"One native camera CLSID exposes all four 720p30/1080p60 media types\n";return 0;
}
