#pragma once
#include <QtCore>
#include <QtGui>
#include <wels/codec_api.h>

// The user provides a trusted decoder library matching the pinned headers.
// No binary is downloaded or installed by the runtime application.
class H264Decoder {
    QLibrary library;
    ISVCDecoder *decoder=nullptr;
    decltype(&WelsDestroyDecoder) destroy=nullptr;
    QString lastError;
public:
    ~H264Decoder(){stop();}
    QString error()const{return lastError;}
    void stop(){
        if(decoder){decoder->Uninitialize();if(destroy)destroy(decoder);}
        decoder=nullptr;destroy=nullptr;
        if(library.isLoaded())library.unload();
    }
    bool start(const QString &path){
        stop();lastError.clear();
        const QFileInfo file(path);
        if(!file.isAbsolute()||!file.isFile()||!file.fileName().contains("openh264",Qt::CaseInsensitive)){
            lastError="Select a trusted OpenH264 2.7.0 decoder library by absolute path";return false;
        }
        library.setFileName(file.absoluteFilePath());
        if(!library.load()){lastError=library.errorString();return false;}
        auto create=reinterpret_cast<decltype(&WelsCreateDecoder)>(library.resolve("WelsCreateDecoder"));
        destroy=reinterpret_cast<decltype(&WelsDestroyDecoder)>(library.resolve("WelsDestroyDecoder"));
        auto version=reinterpret_cast<decltype(&WelsGetCodecVersion)>(library.resolve("WelsGetCodecVersion"));
        if(!create||!destroy||!version){lastError="OpenH264 decoder API unavailable";stop();return false;}
        const auto v=version();
        if(v.uMajor!=2||v.uMinor!=7||v.uRevision!=0){lastError="OpenH264 library must match version 2.7.0";stop();return false;}
        if(create(&decoder)!=0||!decoder){lastError="OpenH264 initialization failed";stop();return false;}
        SDecodingParam parameters{};
        parameters.sVideoProperty.eVideoBsType=VIDEO_BITSTREAM_AVC;
        parameters.eEcActiveIdc=ERROR_CON_DISABLE;
        if(decoder->Initialize(&parameters)!=0){lastError="OpenH264 decoder configuration failed";stop();return false;}
        return true;
    }
    // No picture is also a valid result (e.g. parameter-only input).
    // Return false on unusable frame dimensions or hard protocol errors.
    bool decode(const QByteArray &packet,QImage &image){
        image=QImage();
        if(!decoder||packet.size()<5||packet.size()>1024*1024)return false;
        unsigned char *planes[3]{};
        SBufferInfo info{};
        decoder->DecodeFrameNoDelay(reinterpret_cast<const unsigned char*>(packet.constData()),int(packet.size()),planes,&info);
        if(info.iBufferStatus!=1)return true;
        const auto &b=info.UsrData.sSystemBuffer;
        const int w=b.iWidth,h=b.iHeight,ys=b.iStride[0],cs=b.iStride[1];
        if(w<=0||h<=0||w>1920||h>1080||w%2||h%2||ys<w||cs<w/2||ys>16384||cs>16384||
           !planes[0]||!planes[1]||!planes[2])return false;
        image=QImage(w,h,QImage::Format_RGB888);
        if(image.isNull())return false;
        for(int y=0;y<h;++y){
            auto *out=image.scanLine(y);
            const auto *luma=planes[0]+y*ys;
            const auto *u=planes[1]+(y/2)*cs,*v=planes[2]+(y/2)*cs;
            for(int x=0;x<w;++x){
                const int c=qMax(0,int(luma[x])-16),d=int(u[x/2])-128,e=int(v[x/2])-128;
                out[x*3]=uchar(qBound(0,(298*c+409*e+128)>>8,255));
                out[x*3+1]=uchar(qBound(0,(298*c-100*d-208*e+128)>>8,255));
                out[x*3+2]=uchar(qBound(0,(298*c+516*d+128)>>8,255));
            }
        }
        return true;
    }
};
