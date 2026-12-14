#pragma once
#include <QtCore>
#include <QtGui>
#include "mf_camera_pipe.h"
#include <mfapi.h>
#include <mfvirtualcamera.h>

class MfCameraOutput {
    MfCameraPipe pipe;
    IMFVirtualCamera* camera=nullptr;
    HMODULE sensor=nullptr;
    bool startedMf=false, initializedCom=false;
    QString lastError;
    bool highRate=false;
public:
    ~MfCameraOutput(){stop();}
    bool active()const{return camera!=nullptr;}
    bool highRateActive()const{return active()&&highRate;}
    static bool registered(bool high=false){
        QSettings key(high?"HKEY_LOCAL_MACHINE\\SOFTWARE\\Classes\\CLSID\\{D06172CE-4D47-45AD-8E50-7C59C0DA55AC}\\InprocServer32":
                           "HKEY_LOCAL_MACHINE\\SOFTWARE\\Classes\\CLSID\\{D06172CE-4D47-45AD-8E50-7C59C0DA55AB}\\InprocServer32",QSettings::Registry64Format);
        auto path=QFileInfo(key.value("Default").toString()).canonicalFilePath();
        auto expected=QFileInfo(QCoreApplication::applicationDirPath()+(high?"/camrelay_mf_1080p60.dll":"/camrelay_mf_camera.dll")).canonicalFilePath();
        return !path.isEmpty()&&!expected.isEmpty()&&path.compare(expected,Qt::CaseInsensitive)==0;
    }
    QString error()const{return lastError;}
    bool start(bool high=false){
        stop();lastError.clear();highRate=high;
        auto fail=[this](QString step,HRESULT hr){
            lastError=QString("Windows 11 camera: %1 (0x%2). Rerun setup with DirectShow compatibility mode if needed.")
                .arg(step).arg(quint32(hr),8,16,QChar('0'));stop();return false;};
        if(!registered(high))return fail("source not registered",REGDB_E_CLASSNOTREG);
        auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        initializedCom=SUCCEEDED(hr);
        if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE)return fail("COM initialization",hr);
        hr=MFStartup(MF_VERSION);
        if(FAILED(hr))return fail("Media Foundation startup",hr);
        startedMf=true;
        sensor=LoadLibraryExW(L"mfsensorgroup.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!sensor)return fail("virtual camera API missing",HRESULT_FROM_WIN32(GetLastError()));
        auto create=reinterpret_cast<decltype(&MFCreateVirtualCamera)>(GetProcAddress(sensor,"MFCreateVirtualCamera"));
        if(!create)return fail("virtual camera API missing",E_NOTIMPL);
        if(!pipe.start(high))return fail("local frame pipe could not start",E_ACCESSDENIED);
        hr=create(MFVirtualCameraType_SoftwareCameraSource,MFVirtualCameraLifetime_Session,
            MFVirtualCameraAccess_CurrentUser,L"CamRelay Virtual Camera",
            high?L"{D06172CE-4D47-45AD-8E50-7C59C0DA55AC}":L"{D06172CE-4D47-45AD-8E50-7C59C0DA55AB}",nullptr,0,&camera);
        if(FAILED(hr))return fail("create",hr);
        hr=camera->Start(nullptr);
        if(FAILED(hr))return fail("start",hr);
        return true;
    }
    void clear(){pipe.clear();}
    void stop(){
        pipe.stop();
        if(camera){camera->Stop();camera->Shutdown();camera->Release();camera=nullptr;}
        if(sensor){FreeLibrary(sensor);sensor=nullptr;}
        if(startedMf){MFShutdown();startedMf=false;}
        if(initializedCom){CoUninitialize();initializedCom=false;}
    }
    void push(const QImage& image) {
        if(!camera||image.isNull())return;
        QImage frame(highRate?1920:1280,highRate?1080:720,QImage::Format_RGB32);frame.fill(Qt::black);
        auto scaled=image.scaled(frame.size(),Qt::KeepAspectRatio,Qt::FastTransformation);
        {QPainter p(&frame);p.drawImage((frame.width()-scaled.width())/2,(frame.height()-scaled.height())/2,scaled);}
        pipe.push(frame.constBits(),DWORD(frame.bytesPerLine()));
    }
};
