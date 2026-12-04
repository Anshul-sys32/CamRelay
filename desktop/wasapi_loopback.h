#pragma once
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <QtCore>

// Lives on the desktop UI thread. Polling is nonblocking and bounded per tick.
// Audio engine converts the selected default render endpoint to protocol PCM.
class WasapiLoopback {
    using AudioClient = Microsoft::WRL::ComPtr<IAudioClient>;
    using CaptureClient = Microsoft::WRL::ComPtr<IAudioCaptureClient>;
    AudioClient audio;
    CaptureClient capture;
    bool comOwned=false, started=false;
    QString errorText;
    bool fail(const char *stage,HRESULT hr) {
        errorText=QString::fromLatin1(stage)+QString(" (0x%1)").arg(quint32(hr),8,16,QChar('0'));
        return false;
    }
public:
    ~WasapiLoopback(){stop();}
    QString error() const {return errorText;}
    bool active() const {return started;}
    void stop(){
        if(started&&audio)audio->Stop();
        started=false;capture.Reset();audio.Reset();
        if(comOwned){CoUninitialize();comOwned=false;}
    }
    bool start(){
        stop();errorText.clear();
        const HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(FAILED(init)&&init!=RPC_E_CHANGED_MODE)return fail("COM initialization",init);
        comOwned=SUCCEEDED(init);
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
        Microsoft::WRL::ComPtr<IMMDevice> endpoint;
        HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(devices.GetAddressOf()));
        if(FAILED(hr)){fail("Audio endpoint enumeration",hr);stop();return false;}
        hr=devices->GetDefaultAudioEndpoint(eRender,eMultimedia,endpoint.GetAddressOf());
        if(FAILED(hr)){fail("Default playback endpoint",hr);stop();return false;}
        hr=endpoint->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(audio.GetAddressOf()));
        if(FAILED(hr)){fail("Activate WASAPI",hr);stop();return false;}
        WAVEFORMATEX format{};
        format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=1;format.nSamplesPerSec=48000;
        format.wBitsPerSample=16;format.nBlockAlign=2;format.nAvgBytesPerSec=96000;
        const DWORD flags=AUDCLNT_STREAMFLAGS_LOOPBACK|AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|
            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        hr=audio->Initialize(AUDCLNT_SHAREMODE_SHARED,flags,1000000,0,&format,nullptr);
        if(FAILED(hr)){fail("Initialize loopback PCM",hr);stop();return false;}
        hr=audio->GetService(IID_PPV_ARGS(capture.GetAddressOf()));
        if(FAILED(hr)){fail("Capture service",hr);stop();return false;}
        hr=audio->Start();
        if(FAILED(hr)){fail("Start loopback",hr);stop();return false;}
        started=true;return true;
    }
    bool poll(QByteArray &result){
        result.clear();
        if(!started)return true;
        for(int i=0;i<16;++i){
            UINT32 frames=0;
            HRESULT hr=capture->GetNextPacketSize(&frames);
            if(FAILED(hr))return fail("Loopback packet",hr);
            if(!frames)break;
            BYTE *data=nullptr;DWORD flags=0;
            hr=capture->GetBuffer(&data,&frames,&flags,nullptr,nullptr);
            if(hr==AUDCLNT_S_BUFFER_EMPTY)break;
            if(FAILED(hr))return fail("Loopback buffer",hr);
            // Drop oversized/old audio rather than grow a queue without limit.
            if(frames<=48000){
                if(result.size()+qsizetype(frames)*2>19200)result.clear();
                if(frames<=9600){
                    if((flags&AUDCLNT_BUFFERFLAGS_SILENT)||!data)result.append(QByteArray(qsizetype(frames)*2,'\0'));
                    else result.append(reinterpret_cast<const char*>(data),qsizetype(frames)*2);
                }
            }
            hr=capture->ReleaseBuffer(frames);
            if(FAILED(hr))return fail("Release loopback buffer",hr);
        }
        return true;
    }
};
#endif
