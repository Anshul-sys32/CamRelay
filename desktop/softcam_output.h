#pragma once
#ifdef Q_OS_WIN
#include <QtCore>
#include <QtGui>
#include <cstring>
#include "mf_camera_output.h"

// Bundled independently identified DirectShow filter. Never load an arbitrary DLL.
class SoftcamOutput {
    using Create=void* (__cdecl *)(int,int,float);
    using Send=void (__cdecl *)(void*,const void*);
    using Destroy=void (__cdecl *)(void*);
    QLibrary library;
    MfCameraOutput mf;
    void *camera=nullptr;
    Send sendFrame=nullptr;
    Destroy destroyCamera=nullptr;
    QString lastError;
    QSize dimensions;
    QByteArray pixels;
    QTimer timer;
    QElapsedTimer lastFrame;
    QString dllPath()const{return QCoreApplication::applicationDirPath()+"/camrelay_camera.dll";}
    void deliver(){
        if(camera&&sendFrame&&!pixels.isEmpty()){
            if(lastFrame.isValid()&&lastFrame.elapsed()>2000){pixels.fill('\0');lastFrame.invalidate();}
            sendFrame(camera,pixels.constData());
        }
    }
public:
    SoftcamOutput(){
        timer.setTimerType(Qt::PreciseTimer);
        QObject::connect(&timer,&QTimer::timeout,&timer,[this]{deliver();});
    }
    ~SoftcamOutput(){stop();}
    QString error()const{return lastError;}
    bool active()const{return camera!=nullptr||mf.active();}
    bool directShowRegistered()const{
        QSettings key("HKEY_LOCAL_MACHINE\\SOFTWARE\\Classes\\CLSID\\{E6F5F927-8EA4-4B9D-B72C-2BE40D7D02C1}\\InprocServer32",QSettings::Registry64Format);
        const auto installed=QFileInfo(key.value("Default").toString()).canonicalFilePath();
        const auto bundled=QFileInfo(dllPath()).canonicalFilePath();
        return !installed.isEmpty()&&!bundled.isEmpty()&&installed.compare(bundled,Qt::CaseInsensitive)==0;
    }
    bool nativeMode()const{return !directShowRegistered()&&MfCameraOutput::registered();}
    bool registered()const{return directShowRegistered()||nativeMode();}
    bool highRateAvailable()const{return nativeMode();}
    bool highRateActive()const{return mf.highRateActive();}
    bool runtimeFormat(const QSize& size){
        if(!mf.active()||(size!=QSize(1280,720)&&size!=QSize(1920,1080)))return false;
        mf.setHighRate(size==QSize(1920,1080));return true;
    }
    MfCameraPipe::Stats diagnostics()const{return mf.diagnostics();}
    QString symbolicLink()const{return mf.symbolicLink();}
    QString endpointStatus()const{return mf.endpointStatus();}
    QString registrationStatus()const{
        if(nativeMode())return QStringLiteral("Windows 11 native camera ready; start listening to activate the same camera (720p30 / 1080p60)");
        return registered()?QStringLiteral("CamRelay Virtual Camera registered; start listening to activate"):
            QStringLiteral("Camera not registered for this copy. Run CamRelay Windows setup or use preview-only mode.");
    }
    void clear(){mf.clear();lastFrame.invalidate();if(!pixels.isEmpty()){pixels.fill('\0');deliver();}}
    void stop(){
        timer.stop();clear();mf.stop();
        if(camera&&destroyCamera)destroyCamera(camera);
        camera=nullptr;sendFrame=nullptr;destroyCamera=nullptr;pixels.clear();
        if(library.isLoaded())library.unload();
    }
    bool start(const QSize &size){
        stop();lastError.clear();
        if(!registered()){lastError=registrationStatus();return false;}
        if(nativeMode()){
            const bool high=size==QSize(1920,1080);
            if(size!=QSize(1280,720)&&!high){lastError="Invalid native camera format";return false;}
            if(mf.start(high))return true;lastError=mf.error();return false;
        }
        if(size!=QSize(640,480)&&size!=QSize(1280,720)&&size!=QSize(1920,1080)){
            lastError="Invalid virtual camera dimensions";return false;
        }
        dimensions=size;
        library.setFileName(dllPath());
        if(!library.load()){lastError="CamRelay camera DLL: "+library.errorString();return false;}
        auto create=reinterpret_cast<Create>(library.resolve("scCreateCamera"));
        sendFrame=reinterpret_cast<Send>(library.resolve("scSendFrame"));
        destroyCamera=reinterpret_cast<Destroy>(library.resolve("scDeleteCamera"));
        if(!create||!sendFrame||!destroyCamera){lastError="CamRelay camera sender API unavailable";stop();return false;}
        camera=create(size.width(),size.height(),30.0f);
        if(!camera){lastError="CamRelay camera could not start. Close other CamRelay instances or camera clients and retry.";stop();return false;}
        pixels=QByteArray(size.width()*size.height()*3,'\0');deliver();timer.start(33);
        return true;
    }
    void push(const QImage &image){
        if(mf.active()){mf.push(image);return;}
        if(!camera||image.isNull())return;
        const int w=dimensions.width(),h=dimensions.height();
        QImage output(w,h,QImage::Format_BGR888);output.fill(Qt::black);
        const auto scaled=image.scaled(w,h,Qt::KeepAspectRatio,Qt::FastTransformation);
        {QPainter painter(&output);painter.drawImage((w-scaled.width())/2,(h-scaled.height())/2,scaled);}
        for(int y=0;y<h;++y)
            std::memcpy(pixels.data()+y*w*3,output.constScanLine(y),w*3);
        lastFrame.restart();
    }
};
#endif
