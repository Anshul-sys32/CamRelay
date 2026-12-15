#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>
#include <iostream>
#include <iomanip>
#include <cwchar>
#include "../native/windows/camrelay_fallback.h"
using Microsoft::WRL::ComPtr;
static HRESULT step(const char* name,HRESULT hr){
    std::cout<<name<<": 0x"<<std::hex<<std::setw(8)<<std::setfill('0')<<static_cast<unsigned long>(hr)<<std::dec<<std::endl;
    return hr;
}
static bool inspectFallback(IMFSample* sample,camrelay_fallback::Info& info){
    ComPtr<IMFMediaBuffer> buffer;
    if(FAILED(sample->GetBufferByIndex(0,&buffer)))return false;
    ComPtr<IMF2DBuffer2> twoD;
    if(SUCCEEDED(buffer.As(&twoD))){
        BYTE* scan=nullptr,*base=nullptr;LONG pitch=0;DWORD capacity=0;
        if(FAILED(twoD->Lock2DSize(MF2DBuffer_LockFlags_Read,&scan,&pitch,&base,&capacity)))return false;
        const auto offset=reinterpret_cast<uintptr_t>(scan)-reinterpret_cast<uintptr_t>(base);
        const bool ok=pitch>0&&offset<capacity&&camrelay_fallback::decode(scan,1280,720,size_t(pitch),capacity-offset,info);
        twoD->Unlock2D();
        return ok;
    }
    if(FAILED(sample->ConvertToContiguousBuffer(&buffer)))return false;
    BYTE* data=nullptr;DWORD length=0;
    if(FAILED(buffer->Lock(&data,nullptr,&length)))return false;
    const bool ok=camrelay_fallback::decode(data,1280,720,1280,length,info);
    buffer->Unlock();
    return ok;
}
static HRESULT probe(const wchar_t* link){
    ComPtr<IMFAttributes> attrs;
    HRESULT hr=step("Create device attributes",MFCreateAttributes(&attrs,2));if(FAILED(hr))return hr;
    hr=attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE,MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);if(FAILED(hr))return hr;
    hr=attrs->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK,link);if(FAILED(hr))return hr;
    ComPtr<IMFMediaSource> source;
    hr=step("Open exact camera endpoint",MFCreateDeviceSource(attrs.Get(),&source));if(FAILED(hr))return hr;
    hr=[&]()->HRESULT{
        ComPtr<IMFSourceReader> reader;
        HRESULT h=step("Create source reader",MFCreateSourceReaderFromMediaSource(source.Get(),nullptr,&reader));if(FAILED(h))return h;
        h=reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE);if(FAILED(h))return step("Deselect streams",h);
        h=step("Select video stream",reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE));if(FAILED(h))return h;
        ComPtr<IMFMediaType> chosen;
        for(DWORD i=0;i<32;++i){
            ComPtr<IMFMediaType> type;
            h=reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,i,&type);
            if(h==MF_E_NO_MORE_TYPES)break;
            if(FAILED(h))return step("Enumerate native formats",h);
            UINT32 w=0,ht=0,n=0,d=0;GUID sub{};
            if(FAILED(MFGetAttributeSize(type.Get(),MF_MT_FRAME_SIZE,&w,&ht))||
               FAILED(MFGetAttributeRatio(type.Get(),MF_MT_FRAME_RATE,&n,&d))||
               FAILED(type->GetGUID(MF_MT_SUBTYPE,&sub)))continue;
            std::cout<<"Native "<<w<<"x"<<ht<<" "<<n<<"/"<<d<<" "<<(sub==MFVideoFormat_NV12?"NV12":sub==MFVideoFormat_RGB32?"RGB32":"other")<<std::endl;
            if(w==1280&&ht==720&&n==30&&d==1&&sub==MFVideoFormat_NV12)chosen=type;
        }
        if(!chosen)return step("720p30 NV12 not exposed",MF_E_INVALIDMEDIATYPE);
        h=step("Set 720p30 NV12",reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,chosen.Get()));if(FAILED(h))return h;
        std::cout<<"Waiting for actual video samples..."<<std::endl;
        unsigned received=0,fallbacks=0;DWORD lastSize=0;LONGLONG lastTime=0;
        const auto deadline=GetTickCount64()+6000;
        while(received<8&&GetTickCount64()<deadline){
            DWORD stream=0,flags=0;LONGLONG timestamp=0;ComPtr<IMFSample> sample;
            h=reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,&stream,&flags,&timestamp,&sample);
            if(FAILED(h))return step("ReadSample",h);
            if(flags&MF_SOURCE_READERF_ERROR)return step("Source reader flagged error",E_FAIL);
            if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;
            if(!sample)continue;
            h=sample->GetTotalLength(&lastSize);if(FAILED(h))return step("Sample size",h);
            if(lastSize<1280*720*3/2)return step("Sample too short",MF_E_BUFFERTOOSMALL);
            if(received==0)std::cout<<"First sample: "<<lastSize<<" bytes, flags "<<flags<<std::endl;
            camrelay_fallback::Info info;
            if(inspectFallback(sample.Get(),info)){
                if(!fallbacks)std::cout<<"Native source signature: 0x"<<std::hex<<info.build<<std::dec
                    <<" ("<<(info.build==camrelay_fallback::revision?"matches this build":"different build")<<")"
                    <<"\nSource PID "<<info.pid<<" / session "<<info.hostSession
                    <<"\nActivation client PID "<<info.clientPid
                    <<"\nRoute session "<<info.routeSession<<" / method "<<info.routeMethod
                    <<"\nRoute Win32 error "<<info.routeError<<" / broker read Win32 error "<<info.readError
                    <<"\nBroker read "<<(info.readOk?"succeeded; no fresh frame":"failed")<<std::endl;
                ++fallbacks;
            }
            lastTime=timestamp;++received;
        }
        std::cout<<"Samples received: "<<received<<", last timestamp: "<<lastTime<<std::endl;
        std::cout<<"Fallback signatures: "<<fallbacks<<" of "<<received<<" samples"<<std::endl;
        if(received&&fallbacks==received)std::cout<<"Only diagnostic fallback frames received; no live phone video."<<std::endl;
        if(received&&!fallbacks)std::cout<<"No fallback signature detected. If broker transfers are zero, check for a cached older source; a missing signature alone does not prove this."<<std::endl;
        return received?S_OK:HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }();
    source->Shutdown();
    return step("Capture result",hr);
}
int wmain(int argc,wchar_t** argv){
    if(argc!=2||wcslen(argv[1])>4096)return 2;
    HRESULT hr=step("COM startup",CoInitializeEx(nullptr,COINIT_MULTITHREADED));
    if(FAILED(hr))return 1;
    hr=step("Media Foundation startup",MFStartup(MF_VERSION));
    if(SUCCEEDED(hr)){hr=probe(argv[1]);MFShutdown();}
    CoUninitialize();
    return FAILED(hr)?1:0;
}
