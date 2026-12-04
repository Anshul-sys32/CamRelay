#pragma once
#ifdef Q_OS_WIN
#include <QtCore>
#include <QtGui>
#include <cstring>

// Optional external DirectShow backend. No driver installation or DLL downloads
// are performed by CamRelay. Only an explicitly selected absolute DLL is loaded.
class SoftcamOutput {
    using Create=void* (__cdecl *)(int,int,float);
    using Send=void (__cdecl *)(void*,const unsigned char*);
    using Destroy=void (__cdecl *)(void*);
    QLibrary library;
    void *camera=nullptr;
    Send sendFrame=nullptr;
    Destroy destroyCamera=nullptr;
    QString lastError;
    static constexpr int Width=640, Height=480;
public:
    ~SoftcamOutput(){stop();}
    QString error()const{return lastError;}
    bool active()const{return camera!=nullptr;}
    void stop(){
        if(camera&&destroyCamera)destroyCamera(camera);
        camera=nullptr;sendFrame=nullptr;destroyCamera=nullptr;
        if(library.isLoaded())library.unload();
    }
    bool start(const QString &path){
        stop();lastError.clear();
        QFileInfo info(path);
        if(!info.isAbsolute()||!info.isFile()||info.fileName().compare("softcam.dll",Qt::CaseInsensitive)!=0){
            lastError="Select the absolute path to a trusted x64 softcam.dll";return false;
        }
        library.setFileName(info.absoluteFilePath());
        if(!library.load()){lastError=library.errorString();return false;}
        auto create=reinterpret_cast<Create>(library.resolve("scCreateCamera"));
        sendFrame=reinterpret_cast<Send>(library.resolve("scSendFrame"));
        destroyCamera=reinterpret_cast<Destroy>(library.resolve("scDeleteCamera"));
        if(!create||!sendFrame||!destroyCamera){lastError="Softcam sender API is unavailable";stop();return false;}
        camera=create(Width,Height,10.0f);
        if(!camera){lastError="Softcam camera could not start; check registration and competing senders";stop();return false;}
        return true;
    }
    void push(const QImage &image){
        if(!camera||image.isNull())return;
        QImage output(Width,Height,QImage::Format_BGR888);output.fill(Qt::black);
        const auto scaled=image.scaled(Width,Height,Qt::KeepAspectRatio,Qt::FastTransformation);
        { QPainter painter(&output);painter.drawImage((Width-scaled.width())/2,(Height-scaled.height())/2,scaled); }
        QByteArray pixels(Width*Height*3,'\0');
        for(int y=0;y<Height;++y)
            std::memcpy(pixels.data()+y*Width*3,output.constScanLine(y),Width*3);
        sendFrame(camera,reinterpret_cast<const unsigned char*>(pixels.constData()));
    }
};
#endif
