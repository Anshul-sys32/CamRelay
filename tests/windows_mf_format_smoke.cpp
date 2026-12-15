#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <iostream>
#include "../native/windows/camrelay_fallback.h"
using Microsoft::WRL::ComPtr;
static HRESULT nextEvent(IMFMediaEventGenerator* source,MediaEventType want,IMFMediaEvent** out){
    *out=nullptr;
    auto deadline=GetTickCount64()+3000;
    while(GetTickCount64()<deadline){
        ComPtr<IMFMediaEvent> e;
        HRESULT hr=source->GetEvent(MF_EVENT_FLAG_NO_WAIT,&e);
        if(hr==MF_E_NO_EVENTS_AVAILABLE){Sleep(5);continue;}
        if(FAILED(hr))return hr;
        MediaEventType type=MEUnknown;hr=e->GetType(&type);if(FAILED(hr))return hr;
        HRESULT status=S_OK;hr=e->GetStatus(&status);if(FAILED(hr)||FAILED(status))return FAILED(hr)?hr:status;
        if(type==want){*out=e.Detach();return S_OK;}
    }
    return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
}
static HRESULT sampleTest(IMFMediaSource* source,IMFPresentationDescriptor* pd,IMFMediaType* type,UINT32 w,UINT32 h,UINT32 fps,GUID subtype){
    ComPtr<IMFSampleAllocatorControl> control;
    HRESULT hr=source->QueryInterface(IID_PPV_ARGS(&control));if(FAILED(hr))return hr;
    ComPtr<IMFVideoSampleAllocatorEx> allocator;
    hr=MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(&allocator));if(FAILED(hr))return hr;
    hr=control->SetDefaultAllocator(0,allocator.Get());if(FAILED(hr))return hr;
    hr=pd->SelectStream(0);if(FAILED(hr))return hr;
    PROPVARIANT position;PropVariantInit(&position);
    hr=source->Start(pd,&GUID_NULL,&position);
    if(FAILED(hr)){std::cerr<<"source Start failed\n";return hr;}
    hr=[&]()->HRESULT{
        ComPtr<IMFMediaEvent> event;
        auto result=nextEvent(source,MENewStream,&event);if(FAILED(result))return result;
        PROPVARIANT value;PropVariantInit(&value);
        result=event->GetValue(&value);
        ComPtr<IMFMediaStream> stream;
        if(SUCCEEDED(result)&&value.vt==VT_UNKNOWN&&value.punkVal)result=value.punkVal->QueryInterface(IID_PPV_ARGS(&stream));
        else if(SUCCEEDED(result))result=E_FAIL;
        PropVariantClear(&value);if(FAILED(result))return result;
        event.Reset();result=nextEvent(stream.Get(),MEStreamStarted,&event);if(FAILED(result))return result;
        result=stream->RequestSample(nullptr);if(FAILED(result)){std::cerr<<"RequestSample failed\n";return result;}
        event.Reset();result=nextEvent(stream.Get(),MEMediaSample,&event);if(FAILED(result))return result;
        PropVariantInit(&value);result=event->GetValue(&value);
        ComPtr<IMFSample> sample;
        if(SUCCEEDED(result)&&value.vt==VT_UNKNOWN&&value.punkVal)result=value.punkVal->QueryInterface(IID_PPV_ARGS(&sample));
        else if(SUCCEEDED(result))result=E_FAIL;
        PropVariantClear(&value);if(FAILED(result))return result;
        LONGLONG duration=0;result=sample->GetSampleDuration(&duration);if(FAILED(result)||duration!=10000000LL/fps)return E_FAIL;
        DWORD total=0;result=sample->GetTotalLength(&total);if(FAILED(result)||total!=(subtype==MFVideoFormat_NV12?w*h*3/2:w*h*4))return E_FAIL;
        DWORD size=0;result=sample->GetBufferCount(&size);if(FAILED(result)||!size)return E_FAIL;
        ComPtr<IMFMediaBuffer> buffer;result=sample->GetBufferByIndex(0,&buffer);if(FAILED(result))return result;
        ComPtr<IMF2DBuffer2> twoD;result=buffer.As(&twoD);if(FAILED(result))return result;
        BYTE* scan=nullptr,*start=nullptr;LONG pitch=0;DWORD length=0;
        result=twoD->Lock2DSize(MF2DBuffer_LockFlags_Read,&scan,&pitch,&start,&length);
        if(FAILED(result))return result;
        const DWORD minimum=subtype==MFVideoFormat_NV12?w*h*3/2:w*h*4;
        const bool valid=scan&&start&&pitch&&length>=minimum;
        camrelay_fallback::Info info;
        const auto offset=reinterpret_cast<uintptr_t>(scan)-reinterpret_cast<uintptr_t>(start);
        const bool marker=valid&&pitch>0&&offset<length&&camrelay_fallback::decode(scan,w,h,size_t(pitch),length-offset,info);
        twoD->Unlock2D();
        if(!valid||!marker||info.build!=camrelay_fallback::revision||info.pid!=GetCurrentProcessId())return E_FAIL;
        std::cout<<"Actual sample "<<w<<"x"<<h<<" @ "<<fps<<" received ("<<length<<" bytes)\n";
        return S_OK;
    }();
    HRESULT stop=source->Stop();
    return FAILED(hr)?hr:stop;
}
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
        if(found!=15)return E_FAIL;
        // Request a real 720p NV12 sample. On a CI service session the expected
        // image is diagnostic fallback (no phone), and its signature must identify this DLL.
        for(DWORD i=0;i<count;++i){
            ComPtr<IMFMediaType> type;
            h=handler->GetMediaTypeByIndex(i,&type);if(FAILED(h))return h;
            GUID sub{};UINT32 width=0,height=0;
            h=type->GetGUID(MF_MT_SUBTYPE,&sub);if(FAILED(h))return h;
            h=MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&width,&height);if(FAILED(h))return h;
            if(sub==MFVideoFormat_NV12&&width==1280&&height==720){
                h=handler->SetCurrentMediaType(type.Get());if(FAILED(h))return h;
                return sampleTest(source.Get(),pd.Get(),type.Get(),width,height,30,sub);
            }
        }
        return E_FAIL;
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
