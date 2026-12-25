#include <QtWidgets>
#include <QtNetwork>
#include <QtMultimedia>
#include <QtEndian>
#include <functional>
#include <cstring>
#include <memory>
#include "discovery.h"
#include "pairingqr.h"
#include "app_icon.h"
#include "opus_codec.h"
#include "h264_decoder.h"
#include "identity.h"
#include "release_update.h"
#ifdef Q_OS_WIN
#include "wasapi_loopback.h"
#include "softcam_output.h"
#endif
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/videodev2.h>
#include <cerrno>
#endif

static constexpr int Limit = 1024 * 1024;
static constexpr int AudioLimit = 9600;
static constexpr int Port = 8443;
static QByteArray frame(quint8 type, const QByteArray &data = {}) {
    QByteArray out(5, '\0');
    out[0] = char(type);
    qToBigEndian<quint32>(quint32(data.size()), reinterpret_cast<uchar*>(out.data()+1));
    out += data;
    return out;
}
static QByteArray randomToken() {
    QByteArray bytes(24, '\0');
    for (char &c : bytes) c = char(QRandomGenerator::system()->bounded(256));
    return bytes.toHex();
}
static bool equalToken(const QByteArray &a, const QByteArray &b) {
    if (a.size()!=b.size()) return false;
    unsigned diff=0;
    for (qsizetype i=0;i<a.size();++i) diff |= uchar(a[i]) ^ uchar(b[i]);
    return diff==0;
}
static QAudioFormat pcmFormat() {
    QAudioFormat f; f.setSampleRate(48000); f.setChannelCount(1);
    f.setSampleFormat(QAudioFormat::Int16); return f;
}
class Listener : public QTcpServer {
public:
    std::function<void(qintptr)> accept;
    using QTcpServer::QTcpServer;
protected:
    void incomingConnection(qintptr fd) override { accept(fd); }
};
#ifdef Q_OS_LINUX
class VirtualCamera {
    int fd=-1;
    int width=0, height=0, stride=0, size=0;
public:
    ~VirtualCamera(){closeDevice();}
    static QString findCamRelayDevice(){
        const QDir root("/sys/class/video4linux");
        for(const auto &node:root.entryList(QStringList{"video*"},QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name)){
            if(!QRegularExpression("^video[0-9]+$").match(node).hasMatch())continue;
            QFile name(root.filePath(node+"/name"));
            if(!name.open(QIODevice::ReadOnly)||name.readAll().trimmed()!="CamRelay")continue;
            const QString path="/dev/"+node;
            const int probe=::open(QFile::encodeName(path).constData(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
            if(probe<0)continue;
            v4l2_capability cap{};
            const bool loopback=ioctl(probe,VIDIOC_QUERYCAP,&cap)==0 &&
                QByteArray(reinterpret_cast<const char*>(cap.driver),int(sizeof cap.driver)).split('\0').first()=="v4l2 loopback";
            ::close(probe);
            if(loopback)return path;
        }
        return {};
    }
    void closeDevice(){if(fd>=0) ::close(fd); fd=-1;}
    bool openDevice(const QString &path) {
        closeDevice();
        // Require a conventional video node; never open arbitrary files.
        if (!QRegularExpression("^/dev/video[0-9]+$").match(path).hasMatch()) return false;
        fd=::open(QFile::encodeName(path).constData(), O_RDWR|O_NONBLOCK|O_CLOEXEC);
        if(fd<0) return false;
        v4l2_capability cap{};
        if(ioctl(fd,VIDIOC_QUERYCAP,&cap)<0 ||
           QByteArray(reinterpret_cast<const char*>(cap.driver),int(sizeof cap.driver)).split('\0').first()!="v4l2 loopback") {
            closeDevice();return false;
        }
        v4l2_format fmt{};fmt.type=V4L2_BUF_TYPE_VIDEO_OUTPUT;
        fmt.fmt.pix.width=640;fmt.fmt.pix.height=480;fmt.fmt.pix.pixelformat=V4L2_PIX_FMT_YUYV;
        fmt.fmt.pix.field=V4L2_FIELD_NONE;
        if(ioctl(fd,VIDIOC_S_FMT,&fmt)<0 || fmt.fmt.pix.pixelformat!=V4L2_PIX_FMT_YUYV) {closeDevice();return false;}
        width=int(fmt.fmt.pix.width);height=int(fmt.fmt.pix.height);
        stride=int(fmt.fmt.pix.bytesperline);size=int(fmt.fmt.pix.sizeimage);
        if(width<=0||height<=0||width>1920||height>1080||width%2||stride<width*2||stride>8192||size<stride*height||size>16*1024*1024){closeDevice();return false;}
        return true;
    }
    bool push(const QImage &image) {
        if(fd<0) return false;
        // Preserve the rotated image's aspect ratio within the negotiated output size.
        QImage rgb(width,height,QImage::Format_RGB888);rgb.fill(Qt::black);
        const auto scaled=image.scaled(width,height,Qt::KeepAspectRatio,Qt::FastTransformation);
        {QPainter painter(&rgb);painter.drawImage((width-scaled.width())/2,(height-scaled.height())/2,scaled);}
        QByteArray raw(size,'\0');
        auto y=[](int r,int g,int b){return qBound(16,(66*r+129*g+25*b+128)/256+16,235);};
        auto u=[](int r,int g,int b){return qBound(16,(-38*r-74*g+112*b+128)/256+128,240);};
        auto v=[](int r,int g,int b){return qBound(16,(112*r-94*g-18*b+128)/256+128,240);};
        for(int j=0;j<height;++j){
            const uchar *p=rgb.constScanLine(j);
            uchar *o=reinterpret_cast<uchar*>(raw.data()+j*stride);
            for(int i=0;i<width;i+=2,p+=6,o+=4){
                o[0]=y(p[0],p[1],p[2]);o[1]=(u(p[0],p[1],p[2])+u(p[3],p[4],p[5]))/2;
                o[2]=y(p[3],p[4],p[5]);o[3]=(v(p[0],p[1],p[2])+v(p[3],p[4],p[5]))/2;
            }
        }
        auto written=::write(fd,raw.constData(),size);
        return written==size || (written<0 && (errno==EAGAIN||errno==EWOULDBLOCK));
    }
};
#endif
class Window : public QWidget {
    Listener listener;
    LanDiscovery discovery;
    QLabel *nearbyPhones=new QLabel("Discovery inactive");
    QSslSocket *client=nullptr;
    QSslCertificate cert;
    QSslKey key;
    QByteArray token, rx, audioPending, capturePending;
    bool authenticated=false, quitting=false, opusEnabled=false, h264Enabled=false;
    H264Decoder h264Decoder;
    QLineEdit *h264Path=new QLineEdit;
    QPushButton *browseH264=new QPushButton("Browse…");
    std::unique_ptr<camrelay::Encoder> opusEncoder;
    std::unique_ptr<camrelay::Decoder> opusDecoder;
    QByteArray rememberedHash;
    QPointer<QDialog> qrDialog;
    QPushButton *showQr=new QPushButton("Show pairing QR"), *forget=new QPushButton("Forget remembered phone");
    QCheckBox *rememberPhone=new QCheckBox("Allow remembering one phone (replaces previous)");
    QLabel *trustStatus=new QLabel;
    int modes=0;
    QElapsedTimer lastRx, authAge;
    QTimer tokenTimer;
    QTimer heartbeat, pump;
    QSystemTrayIcon tray;
    QMenu trayMenu;
    QLabel *status=new QLabel("Stopped"), *preview=new QLabel("Camera is idle\nConnect your phone and enable camera");
    QLabel *connectionBadge=new QLabel("Offline");
    QLabel *micState=new QLabel("Off"),*camState=new QLabel("Off"),*speakerState=new QLabel("Off");
    bool darkTheme=true;
    int cameraRotation=0;
    bool cameraMirrored=false;
    QImage lastCameraFrame;
    QComboBox *rotationSelector=new QComboBox;
    QCheckBox *mirrorCamera=new QCheckBox("Mirror");
    static void role(QWidget *w,const char *name){w->setProperty("role",name);}
    static void refreshStyle(QWidget *w){w->style()->unpolish(w);w->style()->polish(w);w->update();}
    void applyTheme(){
        const QString bg=darkTheme?"#101419":"#F4F6F9",surface=darkTheme?"#171D25":"#FFFFFF",
            raised=darkTheme?"#202833":"#E9EEF4",line=darkTheme?"#303B49":"#D8E0EA",
            fg=darkTheme?"#EAF0F7":"#172535",muted=darkTheme?"#A0AEC0":"#526477",
            accent=darkTheme?"#91E4D1":"#087F73",accentText=darkTheme?"#102B25":"#FFFFFF",
            danger=darkTheme?"#FFA8A8":"#A62336", hover=darkTheme?"#2C3845":"#DDE7EF";
        QPalette p;
        p.setColor(QPalette::Window,bg);p.setColor(QPalette::WindowText,fg);
        p.setColor(QPalette::Base,surface);p.setColor(QPalette::AlternateBase,raised);
        p.setColor(QPalette::Text,fg);p.setColor(QPalette::Button,raised);p.setColor(QPalette::ButtonText,fg);
        p.setColor(QPalette::Highlight,accent);p.setColor(QPalette::HighlightedText,accentText);
        p.setColor(QPalette::PlaceholderText,muted);p.setColor(QPalette::Disabled,QPalette::Text,muted);
        p.setColor(QPalette::Disabled,QPalette::ButtonText,muted);
        QApplication::setPalette(p);
        setStyleSheet(QString(R"(
            QWidget { color: %5; font-size: 14px; }
            QWidget#root, QScrollArea, QScrollArea > QWidget > QWidget { background: %1; }
            QFrame[role="card"] { background: %2; border: 1px solid %4; border-radius: 14px; }
            QLabel[role="title"] { font-size: 28px; font-weight: 700; }
            QLabel[role="heading"] { font-size: 18px; font-weight: 700; }
            QLabel[role="muted"] { color: %6; font-size: 13px; }
            QLabel[role="status"] { color: %6; font-size: 13px; padding: 3px; }
            QLabel[role="chip"] { background: %3; color: %6; border: 1px solid %4; border-radius: 9px; padding: 5px 10px; font-weight: 600; }
            QLabel[role="chip"][live="true"] { color: %7; border-color: %7; }
            QLabel#preview { background: #0C1118; color: #A9B7C7; border-radius: 10px; font-size: 14px; }
            QPushButton { background: %3; color: %5; border: 1px solid %4; border-radius: 9px; padding: 9px 14px; min-height: 20px; font-weight: 600; }
            QPushButton:hover { background: %10; }
            QPushButton:pressed { border-color: %7; }
            QPushButton:disabled { color: %6; background: %1; border-color: %4; }
            QPushButton[role="primary"]:enabled { background: %7; color: %8; border-color: %7; }
            QPushButton[role="primary"]:hover { border-color: %5; }
            QPushButton[role="danger"]:enabled { color: %9; border-color: %9; background: %2; }
            QPushButton[role="nav"] { background: transparent; border-color: transparent; color: %6; text-align: left; }
            QPushButton[role="nav"]:checked { background: %3; color: %5; border-color: %4; }
            QPushButton[role="nav"]:hover { background: %3; }
            QLineEdit, QComboBox { background: %1; border: 1px solid %4; border-radius: 8px; padding: 9px; min-height: 20px; selection-background-color: %7; selection-color: %8; }
            QLineEdit:focus, QComboBox:focus, QPushButton:focus { border-color: %7; }
            QLineEdit:disabled, QComboBox:disabled { color: %6; }
            QComboBox QAbstractItemView { background: %2; color: %5; selection-background-color: %3; selection-color: %5; }
            QCheckBox { spacing: 9px; padding: 5px 0; }
            QScrollBar:vertical { background: transparent; width: 9px; margin: 2px; }
            QScrollBar::handle:vertical { background: %4; border-radius: 3px; min-height: 32px; }
            QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
            QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
            QMenu { background: %2; border: 1px solid %4; padding: 5px; }
            QMenu::item { padding: 8px 18px; }
            QMenu::item:selected { background: %3; }
        )").arg(bg,surface,raised,line,fg,muted,accent,accentText,danger).arg(hover));
    }
    QLineEdit *certificate=new QLineEdit, *privateKey=new QLineEdit;
    QLineEdit *pin=new QLineEdit, *pairToken=new QLineEdit;
    QLineEdit *videoNode=new QLineEdit;
    QComboBox *outputs=new QComboBox, *inputs=new QComboBox;
    QPushButton *startButton=new QPushButton("Start listening"), *stopButton=new QPushButton("Stop / disconnect");
    QCheckBox *allowSpeaker=new QCheckBox("Allow paired phone to receive PC audio");
    QPushButton *generateIdentity=new QPushButton("Create / use local certificate");
    QLabel *mediaInfo=new QLabel;
    QString mediaError;
#ifdef Q_OS_WIN
    QCheckBox *systemAudio=new QCheckBox("Capture default Windows playback (WASAPI)");
    WasapiLoopback loopback;
    SoftcamOutput windowsCamera;
    QCheckBox *virtualCameraEnabled=new QCheckBox("Enable CamRelay Virtual Camera");
    QComboBox *virtualCameraFormat=new QComboBox;
    QElapsedTimer sourceRateClock,highRatePreviewClock;
    int sourceRateFrames=0;
    QLabel *virtualCameraStatus=new QLabel;
    QLabel *virtualCameraDiagnostics=new QLabel;
    QLabel *cameraProbeStatus=new QLabel;
    QProcess cameraProbe;
    QTimer cameraProbeTimeout;
    QByteArray cameraProbeLog;
    ULONGLONG probeTransfers=0;
    QTimer cameraStatsTimer;
    ULONGLONG lastPublished=0,lastDelivered=0,lastFreshDelivered=0,lastStatsTick=0;
#endif
    QList<QAudioDevice> outputDevices,inputDevices;
    std::unique_ptr<QAudioSink> sink;
    QAudioFormat sinkFormat;
    std::unique_ptr<QAudioSource> source;
    QIODevice *sinkIo=nullptr;
#ifdef Q_OS_LINUX
    VirtualCamera virtualCamera;
#endif
    void updateTrust(){trustStatus->setText(rememberedHash.isEmpty()?"No remembered phone":"One phone remembered");forget->setEnabled(!rememberedHash.isEmpty());}
    void closeQr(){if(qrDialog)qrDialog->close();}
    void renewToken(){token=randomToken();pairToken->setText(QString::fromLatin1(token));}
    void updateStatus(const QString &s){
        status->setText(s);tray.setToolTip("CamRelay: "+s);
        connectionBadge->setText(authenticated?"Connected":listener.isListening()?"Listening":"Offline");
        connectionBadge->setProperty("live",authenticated||listener.isListening());refreshStyle(connectionBadge);
        const QList<QPair<QLabel*,int>> labels={{micState,1},{camState,2},{speakerState,4}};
        for(const auto &entry:labels){bool on=authenticated&&(modes&entry.second);entry.first->setText(on?"Active":"Off");
            entry.first->setProperty("live",on);refreshStyle(entry.first);}
    }
    void send(quint8 type,const QByteArray &data={}){
        if(!client||!client->isEncrypted())return;
        if(type==4&&client->bytesToWrite()>=19200)return; // Drop stale speaker audio under backpressure.
        if(client->bytesToWrite()>256*1024){client->disconnectFromHost();return;}
        client->write(frame(type,data));
    }
    void stopMedia(){
        pump.stop();
#ifdef Q_OS_WIN
        loopback.stop();windowsCamera.clear();
        if(windowsCamera.active())virtualCameraStatus->setText("Active: waiting for phone video (black output)");
#endif
        if(source) source->stop();
        if(sink) sink->stop();
        source.reset();sink.reset();sinkIo=nullptr;sinkFormat=QAudioFormat{};
        opusEncoder.reset();opusDecoder.reset();h264Decoder.stop();
        audioPending.clear();capturePending.clear();
#ifdef Q_OS_LINUX
        virtualCamera.closeDevice();
#endif
        lastCameraFrame=QImage();
        preview->clear();preview->setText("Camera is idle\nConnect your phone and enable camera");
        mediaInfo->clear();
    }
    void disconnectClient(){
        const bool wasAuthenticated=authenticated;
        heartbeat.stop();stopMedia();authenticated=false;opusEnabled=false;h264Enabled=false;modes=0;rx.clear();
        if(client){auto *s=client;client=nullptr;s->disconnect(this);s->abort();s->deleteLater();}
        if(listener.isListening()){
            if(wasAuthenticated){closeQr();renewToken();}
            showQr->setEnabled(true);
            updateStatus("Listening; ready for pairing or remembered phone");
        }
    }
    void stopAll(){
        closeQr();showQr->setEnabled(false);tokenTimer.stop();
        if(authenticated&&client){send(10);client->flush();}
        discovery.stop();
        nearbyPhones->setText("Discovery inactive");
        listener.close();disconnectClient();token.clear();pairToken->clear();
        startButton->setEnabled(true);stopButton->setEnabled(false);
        for(auto *w:{static_cast<QWidget*>(certificate),static_cast<QWidget*>(privateKey),static_cast<QWidget*>(outputs),static_cast<QWidget*>(inputs),static_cast<QWidget*>(allowSpeaker),static_cast<QWidget*>(videoNode)})w->setEnabled(true);
        generateIdentity->setEnabled(true);h264Path->setEnabled(true);browseH264->setEnabled(true);
#ifdef Q_OS_WIN
        systemAudio->setEnabled(true);inputs->setEnabled(!systemAudio->isChecked());
        if(cameraProbe.state()!=QProcess::NotRunning){cameraProbe.kill();cameraProbe.waitForFinished(500);}
        cameraProbeTimeout.stop();
        windowsCamera.stop();sourceRateClock.invalidate();highRatePreviewClock.invalidate();sourceRateFrames=0;virtualCameraEnabled->setEnabled(true);virtualCameraFormat->setEnabled(true);
        virtualCameraStatus->setText(windowsCamera.registrationStatus());
#endif
        updateStatus("Stopped");
    }
    static QByteArray convertMicPcm(const QByteArray &pcm,const QAudioFormat &format){
        if(!format.isValid()||format.sampleRate()<8000||format.sampleRate()>192000||
           format.channelCount()<1||format.channelCount()>8||pcm.isEmpty()||pcm.size()%2)return {};
        int bytesPerSample=0;
        switch(format.sampleFormat()){
            case QAudioFormat::UInt8: bytesPerSample=1;break;
            case QAudioFormat::Int16: bytesPerSample=2;break;
            case QAudioFormat::Int32: case QAudioFormat::Float: bytesPerSample=4;break;
            default:return {};
        }
        const qsizetype sourceFrames=pcm.size()/2;
        const qsizetype outputFrames=qMax<qsizetype>(1,qRound64(double(sourceFrames)*format.sampleRate()/48000.0));
        const qsizetype frameBytes=qsizetype(format.channelCount())*bytesPerSample;
        if(outputFrames>192000||outputFrames*frameBytes>4*1024*1024)return {};
        QByteArray result(outputFrames*frameBytes,'\\0');
        auto sampleAt=[&](qsizetype frame)->double{
            frame=qBound<qsizetype>(0,frame,sourceFrames-1);
            return double(qFromLittleEndian<qint16>(reinterpret_cast<const uchar*>(pcm.constData()+frame*2)))/32768.0;
        };
        for(qsizetype i=0;i<outputFrames;++i){
            const double position=double(i)*48000.0/format.sampleRate();
            const qsizetype left=qMin<qsizetype>(qsizetype(position),sourceFrames-1);
            const qsizetype right=qMin<qsizetype>(left+1,sourceFrames-1);
            const double fraction=position-double(left);
            const double value=qBound(-1.0,sampleAt(left)*(1.0-fraction)+sampleAt(right)*fraction,1.0);
            uchar *frame=reinterpret_cast<uchar*>(result.data()+i*frameBytes);
            for(int channel=0;channel<format.channelCount();++channel){
                uchar *out=frame+channel*bytesPerSample;
                switch(format.sampleFormat()){
                    case QAudioFormat::UInt8:
                        out[0]=uchar(qBound(0,int(qRound(value*127.0+128.0)),255));break;
                    case QAudioFormat::Int16:
                        qToLittleEndian<qint16>(qint16(qBound(-32768,int(qRound(value*32767.0)) ,32767)),out);break;
                    case QAudioFormat::Int32:
                        qToLittleEndian<qint32>(qint32(value*2147483647.0),out);break;
                    case QAudioFormat::Float:{
                        const float converted=float(value);std::memcpy(out,&converted,sizeof(converted));break;
                    }
                    default:return {};
                }
            }
        }
        return result;
    }
    void queueCaptured(const QByteArray &bytes){
        capturePending+=bytes;
        if(capturePending.size()>AudioLimit*2)capturePending=capturePending.right(AudioLimit);
        while(capturePending.size()>=1920){
            const auto pcm=capturePending.left(1920);capturePending.remove(0,1920);
            if(opusEnabled){
                if(!opusEncoder)continue;
                QByteArray packet(camrelay::PacketBytes,'\0');
                const int n=opusEncoder->encode(reinterpret_cast<const uint8_t*>(pcm.constData()),pcm.size(),reinterpret_cast<uint8_t*>(packet.data()));
                if(n>0){packet.resize(n);send(4,packet);}
            }else send(4,pcm);
        }
    }
    bool startMedia(){
        mediaError.clear();
        if(h264Enabled&&(modes&2)&&!h264Decoder.start(h264Path->text().trimmed())){mediaError=h264Decoder.error();return false;}
        auto f=pcmFormat();
        if(opusEnabled&&(modes&1)){opusDecoder=std::make_unique<camrelay::Decoder>();if(!opusDecoder->ok()){mediaError="Opus decoder unavailable";return false;}}
        if(opusEnabled&&(modes&4)){opusEncoder=std::make_unique<camrelay::Encoder>();if(!opusEncoder->ok()){mediaError="Opus encoder unavailable";return false;}}
        if(modes&1){
            if(outputs->currentIndex()<0||outputs->currentIndex()>=outputDevices.size()){
                mediaError="No PC playback device is selected for the phone microphone";return false;
            }
            auto d=outputDevices.at(outputs->currentIndex());
            sinkFormat=d.preferredFormat();
            if(!sinkFormat.isValid()||sinkFormat.sampleRate()<8000||sinkFormat.sampleRate()>192000||
               sinkFormat.channelCount()<1||sinkFormat.channelCount()>8||
               (sinkFormat.sampleFormat()!=QAudioFormat::UInt8&&sinkFormat.sampleFormat()!=QAudioFormat::Int16&&
                sinkFormat.sampleFormat()!=QAudioFormat::Int32&&sinkFormat.sampleFormat()!=QAudioFormat::Float)){
                mediaError="The selected PC playback device reports an unsupported audio format";return false;
            }
            sink=std::make_unique<QAudioSink>(d,sinkFormat);
            sink->setBufferSize(int(qMax<qsizetype>(9600,sinkFormat.bytesForDuration(200000))));
            sinkIo=sink->start();
            if(!sinkIo){mediaError="Could not open PC playback device: "+d.description();sink.reset();return false;}
            mediaInfo->setText(QString("Phone microphone: %1 · %2 Hz · %3 channel(s)")
                .arg(d.description()).arg(sinkFormat.sampleRate()).arg(sinkFormat.channelCount()));
            pump.start(10);
        }
        if(modes&4){
            if(!allowSpeaker->isChecked()){mediaError="PC audio sharing is disabled";return false;}
#ifdef Q_OS_WIN
            if(systemAudio->isChecked()){
                // Avoid the common direct feedback path when phone mic is played
                // through the same default playback endpoint that we capture.
                if((modes&1)&&outputs->currentIndex()>=0&&outputDevices.at(outputs->currentIndex())==QMediaDevices::defaultAudioOutput()){
                    mediaError="Choose a separate virtual mic output before enabling mic + system audio";return false;
                }
                if(!loopback.start()){mediaError=loopback.error();return false;}
                pump.start(10);mediaInfo->setText("Speaker: WASAPI default playback");
            }else
#endif
            {
            if(inputs->currentIndex()<0){mediaError="Select a PC audio input";return false;}
            auto d=inputDevices.at(inputs->currentIndex());if(!d.isFormatSupported(f))return false;
            source=std::make_unique<QAudioSource>(d,f);source->setBufferSize(4800);
            auto *io=source->start();if(!io)return false;
            connect(io,&QIODevice::readyRead,this,[this,io]{
                queueCaptured(io->readAll());
            });
            mediaInfo->setText("Speaker: selected capture device");
            }
        }
#ifdef Q_OS_LINUX
        if((modes&2)&&!videoNode->text().trimmed().isEmpty()){
            if(!virtualCamera.openDevice(videoNode->text().trimmed())){
                mediaError="Cannot open virtual camera "+videoNode->text().trimmed()+"; check v4l2loopback, permissions and other producers";
                return false;
            }
        }
#endif
#ifdef Q_OS_WIN
        // Keep the sender running while listening, including phone reconnects.
#endif
        return true;
    }
    QImage orientedFrame(const QImage &image) const{
        QImage result=image;
        if(cameraRotation!=0)result=result.transformed(QTransform().rotate(cameraRotation),Qt::FastTransformation);
        // Mirror the displayed horizontal axis, after rotation.
        if(cameraMirrored)result=result.mirrored(true,false);
        return result;
    }
    void displayFrame(const QImage &image){
        if(preview->isVisible()&&!image.isNull()&&!preview->contentsRect().isEmpty())
            preview->setPixmap(QPixmap::fromImage(image).scaled(preview->contentsRect().size(),Qt::KeepAspectRatio,Qt::SmoothTransformation));
    }
    void refreshCameraPreview(){
        if(!lastCameraFrame.isNull())displayFrame(orientedFrame(lastCameraFrame));
    }
    void publishFrame(const QImage &image){
        lastCameraFrame=image;
        const QImage oriented=orientedFrame(image);
        #ifdef Q_OS_WIN
        // Keep the webcam at its own cadence; cap the UI preview in high-rate mode.
        if(!windowsCamera.highRateActive()||!highRatePreviewClock.isValid()||highRatePreviewClock.elapsed()>=33){
            displayFrame(oriented);highRatePreviewClock.start();
        }
        windowsCamera.push(oriented);
        if(windowsCamera.active()){
            if(windowsCamera.highRateActive()){
                if(!sourceRateClock.isValid()){sourceRateClock.start();sourceRateFrames=0;}
                ++sourceRateFrames;
                if(sourceRateClock.elapsed()>=1000){
                    const double fps=sourceRateFrames*1000.0/sourceRateClock.elapsed();
                    virtualCameraStatus->setText(QString("Active: preferred 1080p; source %1x%2 · %3 decoded FPS (client format shown below)")
                        .arg(image.width()).arg(image.height()).arg(fps,0,'f',1));
                    sourceRateClock.restart();sourceRateFrames=0;
                }
            }else virtualCameraStatus->setText("Active: "+virtualCameraFormat->currentText()+"; receiving phone video");
        }
#else
        displayFrame(oriented);
#endif
#ifdef Q_OS_LINUX
        if(!videoNode->text().trimmed().isEmpty()&&!virtualCamera.push(oriented)){disconnectClient();updateStatus("Virtual camera write failed");}
#endif
    }
    void handle(quint8 type,const QByteArray &data){
        if(!authenticated){
            const bool fresh=(type==1||type==8);
            const bool resume=(type==9);
            const QByteArray supplied=data.mid(1);
            const bool validFresh=fresh&&supplied.size()==48&&equalToken(supplied,token);
            const bool validResume=resume&&supplied.size()==48&&!rememberedHash.isEmpty()&&
                equalToken(QCryptographicHash::hash(supplied,QCryptographicHash::Sha256),rememberedHash);
            if(data.size()!=49||(!validFresh&&!validResume)){disconnectClient();return;}
            if(type==8&&!rememberPhone->isChecked()){send(7,"Remembering not allowed on PC");client->flush();disconnectClient();return;}
            const int flags=uchar(data[0]);
            opusEnabled=(flags&0x80)!=0;h264Enabled=(flags&0x40)!=0;modes=flags&7;
            if(!modes||(flags&~0xc7)||!startMedia()){
                const auto reason=mediaError.isEmpty()?QString("Requested device or format unavailable"):mediaError;
                send(7,reason.toUtf8());client->flush();disconnectClient();updateStatus(reason);return;
            }
            QByteArray credential;
            if(type==8){
                credential=randomToken();
                auto hash=QCryptographicHash::hash(credential,QCryptographicHash::Sha256);
                QSettings settings;settings.setValue("pairing/phoneHash",hash);settings.sync();
                if(settings.status()!=QSettings::NoError){settings.remove("pairing/phoneHash");rememberedHash.clear();updateTrust();disconnectClient();return;}
                rememberedHash=hash;updateTrust();
            }
            authenticated=true;closeQr();renewToken();showQr->setEnabled(false);
            send(5,credential);updateStatus("Streaming with "+client->peerAddress().toString());return;
        }
        if(type==6 && data.isEmpty()) return;
        if(type==11 && data.size()==1){
            const int requested=uchar(data[0]);
            if(requested<1||requested>7){disconnectClient();return;}
            stopMedia();modes=requested;
            if(!startMedia()){
                const auto reason=mediaError.isEmpty()?QString("Requested device or format unavailable"):mediaError;
                // A failed mode transition is terminal, not a silent partial configuration.
                client->write(frame(13,reason.toUtf8()));client->flush();
                client->disconnectFromHost();updateStatus(reason);return;
            }
            client->write(frame(12,QByteArray(1,char(modes))));
            updateStatus("Streaming with "+client->peerAddress().toString());return;
        }
        if(type==2 && (modes&1)){
            QByteArray pcm;
            if(opusEnabled){
                if(!opusDecoder||data.size()<1||data.size()>camrelay::PacketBytes){disconnectClient();return;}
                pcm.resize(camrelay::PcmBytes);
                if(opusDecoder->decode(reinterpret_cast<const uint8_t*>(data.constData()),data.size(),reinterpret_cast<uint8_t*>(pcm.data()))!=camrelay::PcmBytes){disconnectClient();return;}
            }else{
                if(data.isEmpty()||data.size()>AudioLimit||data.size()%2!=0){disconnectClient();return;}
                pcm=data;
            }
            const QByteArray converted=convertMicPcm(pcm,sinkFormat);
            if(converted.isEmpty()){disconnectClient();updateStatus("Could not convert phone microphone audio to the selected PC playback format");return;}
            const qsizetype pendingLimit=qMax<qsizetype>(AudioLimit,sinkFormat.bytesForDuration(200000));
            if(audioPending.size()+converted.size()>pendingLimit)audioPending.clear();
            audioPending+=converted;return;
        }
        if(type==3 && (modes&2) && !h264Enabled && !data.isEmpty()){
            QBuffer buffer;buffer.setData(data);buffer.open(QIODevice::ReadOnly);
            QImageReader reader(&buffer,"jpeg");
            const QSize s=reader.size();
            if(!s.isValid()||s.width()>1920||s.height()>1080){disconnectClient();return;}
            QImage image=reader.read();if(image.isNull()){disconnectClient();return;}
            publishFrame(image);return;
        }
        if(type==14&&(modes&2)&&h264Enabled&&data.size()>5&&(data[0]==0||data[0]==1)){
            QImage image;
            if(!h264Decoder.decode(data.mid(1),image)){disconnectClient();return;}
            if(!image.isNull())publishFrame(image);
            return;
        }
        disconnectClient();
    }
    void receive(){
        auto *s=client;if(!s)return;
        rx+=s->readAll();
        if(rx.size()>2*Limit+10){disconnectClient();return;}
        while(client==s && rx.size()>=5){
            quint8 type=uchar(rx[0]);
            auto n=qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(rx.constData()+1));
            if(n>Limit){disconnectClient();return;}
            if(rx.size()<qsizetype(n)+5)break;
            auto data=rx.mid(5,n);rx.remove(0,n+5);lastRx.restart();handle(type,data);
        }
    }
    void accept(qintptr fd){
        auto *s=new QSslSocket(this);
        if(!s->setSocketDescriptor(fd)){s->deleteLater();return;}
        if(client){s->abort();s->deleteLater();return;}
        client=s;s->setReadBufferSize(2*Limit+10);
        s->setLocalCertificate(cert);s->setPrivateKey(key);
        s->setProtocol(QSsl::TlsV1_2OrLater);s->setPeerVerifyMode(QSslSocket::VerifyNone);
        connect(s,&QSslSocket::readyRead,this,[this,s]{if(client==s)receive();});
        connect(s,&QSslSocket::disconnected,this,[this,s]{if(client==s)disconnectClient();});
        connect(s,&QSslSocket::errorOccurred,this,[this,s](auto){if(client==s)disconnectClient();});
        lastRx.start();authAge.start();heartbeat.start(3000);
        s->startServerEncryption();updateStatus("Authenticating device");
    }
    void begin(){
        if(!QSslSocket::supportsSsl()){updateStatus("TLS backend unavailable");return;}
        QFile cf(certificate->text()),kf(privateKey->text());
        if(!cf.open(QIODevice::ReadOnly)||!kf.open(QIODevice::ReadOnly)){updateStatus("Create a local certificate in Connect or select existing files in Advanced security");return;}
        cert=QSslCertificate(&cf,QSsl::Pem);key=QSslKey(&kf,QSsl::Rsa,QSsl::Pem);
        if(cert.isNull()||key.isNull()||cert.expiryDate()<QDateTime::currentDateTimeUtc()||cert.effectiveDate()>QDateTime::currentDateTimeUtc()){updateStatus("Invalid or expired certificate / RSA key");return;}
        if(!listener.listen(QHostAddress::AnyIPv4,Port)){updateStatus(listener.errorString());return;}
#ifdef Q_OS_WIN
        if(virtualCameraEnabled->isChecked()){
            if(!windowsCamera.start(virtualCameraFormat->currentData().toSize())){
                listener.close();virtualCameraStatus->setText(windowsCamera.error());updateStatus(windowsCamera.error());return;
            }
            virtualCameraStatus->setText("Active: "+virtualCameraFormat->currentText()+"; waiting for phone frames");
        }else virtualCameraStatus->setText("Disabled (preview only)");
#endif
        pin->setText(QString::fromLatin1(cert.digest(QCryptographicHash::Sha256).toHex()));
        renewToken();tokenTimer.start(120000);
        startButton->setEnabled(false);stopButton->setEnabled(true);
        for(auto *w:{static_cast<QWidget*>(certificate),static_cast<QWidget*>(privateKey),static_cast<QWidget*>(outputs),static_cast<QWidget*>(inputs),static_cast<QWidget*>(allowSpeaker),static_cast<QWidget*>(videoNode)})w->setEnabled(false);
        showQr->setEnabled(true);generateIdentity->setEnabled(false);h264Path->setEnabled(false);browseH264->setEnabled(false);
#ifdef Q_OS_WIN
        systemAudio->setEnabled(false);virtualCameraEnabled->setEnabled(false);virtualCameraFormat->setEnabled(windowsCamera.nativeMode());
#endif
        const bool found=discovery.start();
        updateStatus(found ? "Listening on TCP 8443; LAN discovery active" : "Listening on TCP 8443; discovery unavailable (manual IP works)");
    }
protected:
    bool eventFilter(QObject *object,QEvent *event) override{
        if(object==preview&&(event->type()==QEvent::Resize||event->type()==QEvent::Show)){
            QTimer::singleShot(0,this,[this]{refreshCameraPreview();});
        }
        return QWidget::eventFilter(object,event);
    }
    void closeEvent(QCloseEvent *event) override {
        if(!quitting&&tray.isVisible()){hide();event->ignore();}
        else {stopAll();event->accept();}
    }
public:
    Window(){
        setWindowTitle("CamRelay");setObjectName("root");resize(1080,740);setMinimumSize(680,580);
        auto *layout=new QVBoxLayout(this);layout->setContentsMargins(22,20,22,20);layout->setSpacing(16);
        auto label=[](const QString &text,const char *kind){auto *l=new QLabel(text);role(l,kind);l->setWordWrap(true);l->setTextFormat(Qt::PlainText);return l;};
        auto *header=new QHBoxLayout;
        auto *brand=new QVBoxLayout;brand->setSpacing(2);
        brand->addWidget(label("CamRelay","title"));brand->addWidget(label("Your devices, connected locally.","muted"));
        header->addLayout(brand);header->addStretch();
        role(connectionBadge,"chip");header->addWidget(connectionBadge,0,Qt::AlignVCenter);
        auto *themeButton=new QPushButton;darkTheme=QSettings().value("appearance/dark",true).toBool();
        auto themeText=[this,themeButton]{themeButton->setText(darkTheme?"Light mode":"Dark mode");};
        themeText();header->addWidget(themeButton,0,Qt::AlignVCenter);
        connect(themeButton,&QPushButton::clicked,this,[this,themeText]{darkTheme=!darkTheme;QSettings().setValue("appearance/dark",darkTheme);themeText();applyTheme();});
        layout->addLayout(header);
        auto *form=new QFormLayout;auto *routing=new QFormLayout;auto *security=new QFormLayout;
        for(auto *panel:{form,routing,security}){panel->setRowWrapPolicy(QFormLayout::WrapAllRows);panel->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);panel->setSpacing(9);panel->setContentsMargins(16,16,16,16);}
        const auto identity=localIdentity(false);
        certificate->setText(identity.ok()?identity.certificate:QString("cert.pem"));
        privateKey->setText(identity.ok()?identity.key:QString("key.pem"));
        pin->setReadOnly(true);pairToken->setReadOnly(true);
        connect(generateIdentity,&QPushButton::clicked,this,[this]{
            if(listener.isListening())return;
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const auto identity=localIdentity(true);
            QApplication::restoreOverrideCursor();
            if(!identity.ok()){QMessageBox::warning(this,"Local certificate",identity.error);return;}
            certificate->setText(identity.certificate);privateKey->setText(identity.key);
            updateStatus("Local certificate ready; start listening");
        });
        pairToken->setEchoMode(QLineEdit::Password);auto *reveal=new QCheckBox("Show pairing token");
        connect(reveal,&QCheckBox::toggled,this,[this](bool checked){pairToken->setEchoMode(checked?QLineEdit::Normal:QLineEdit::Password);});
        outputDevices=QMediaDevices::audioOutputs();inputDevices=QMediaDevices::audioInputs();
        for(auto d:outputDevices)outputs->addItem(d.description());
        for(auto d:inputDevices)inputs->addItem(d.description());
        outputs->setCurrentIndex(outputDevices.indexOf(QMediaDevices::defaultAudioOutput()));
        inputs->setCurrentIndex(inputDevices.indexOf(QMediaDevices::defaultAudioInput()));
        QStringList addresses;for(auto a:QNetworkInterface::allAddresses())if(a.protocol()==QAbstractSocket::IPv4Protocol&&!a.isLoopback())addresses<<a.toString();
        form->addRow(label("Pair a phone","heading"));form->addRow(label("Start listening, then scan the QR code in the Android app.","muted"));
        form->addRow("PC addresses",label(addresses.isEmpty()?"No LAN address":addresses.join(", "),"muted"));
        nearbyPhones->setTextFormat(Qt::PlainText);nearbyPhones->setWordWrap(true);
        form->addRow("Nearby phones · unverified",nearbyPhones);
        discovery.changed=[this](const QString &text){nearbyPhones->setText(text);};
        discovery.busy=[this]{return client!=nullptr;};
        rememberedHash=QSettings().value("pairing/phoneHash").toByteArray();if(rememberedHash.size()!=32)rememberedHash.clear();
        rememberPhone->setChecked(true);updateTrust();showQr->setEnabled(false);
        form->addRow(showQr);form->addRow(generateIdentity);
        form->addRow(rememberPhone);form->addRow(trustStatus,forget);
        connect(forget,&QPushButton::clicked,this,[this]{
            if(QMessageBox::question(this,"Forget phone","Revoke saved access and disconnect any current phone?")!=QMessageBox::Yes)return;
            QSettings settings;settings.remove("pairing/phoneHash");settings.sync();
            if(settings.status()!=QSettings::NoError){QMessageBox::warning(this,"CamRelay","Could not persist revocation. Check application settings permissions.");return;}
            rememberedHash.clear();updateTrust();closeQr();
            if(authenticated&&client){send(10);client->flush();}
            disconnectClient();
        });
        connect(showQr,&QPushButton::clicked,this,[this]{
            if(!listener.isListening()||client||qrDialog)return;
            QStringList ips;for(const auto &address:QNetworkInterface::allAddresses())if(address.protocol()==QAbstractSocket::IPv4Protocol&&!address.isLoopback()&&!address.isLinkLocal())ips<<address.toString();
            ips.removeDuplicates();if(ips.isEmpty()){QMessageBox::warning(this,"CamRelay","No LAN IPv4 address available.");return;}
            bool ok=false;const auto ip=QInputDialog::getItem(this,"Pair phone","Select the PC address on your phone network",ips,0,false,&ok);
            if(!ok||!listener.isListening()||client)return;
            renewToken();tokenTimer.start(120000);
            try{qrDialog=showPairingQr(this,ip,pin->text(),QString::fromLatin1(token));}
            catch(const std::exception &){QMessageBox::warning(this,"CamRelay","Unable to generate QR code.");}
        });
        security->addRow(label("Connection credentials","heading"));security->addRow(label("Only share credentials directly with your own phone.","muted"));
        security->addRow("TLS certificate",certificate);security->addRow("RSA private key",privateKey);
        security->addRow("SHA-256 certificate pin",pin);security->addRow("Pairing token",pairToken);security->addRow(reveal);
        routing->addRow(label("Audio and camera routing","heading"));routing->addRow(label("Choose the devices to use before starting the listener.","muted"));
        routing->addRow("Phone mic output",outputs);routing->addRow("PC audio input",inputs);routing->addRow(allowSpeaker);
#ifdef Q_OS_WIN
        routing->addRow(systemAudio);systemAudio->setChecked(true);
        virtualCameraEnabled->setChecked(QSettings().value("camera/windowsEnabled",windowsCamera.registered()).toBool());
        virtualCameraFormat->addItem("720p / 30 FPS",QSize(1280,720));
        if(!windowsCamera.nativeMode()){
            virtualCameraFormat->addItem("1080p / 30 FPS",QSize(1920,1080));
            virtualCameraFormat->addItem("480p / 30 FPS",QSize(640,480));
        }else if(windowsCamera.highRateAvailable()){
            virtualCameraFormat->addItem("1080p / 60 FPS (experimental)",QSize(1920,1080));
        }
        const QString cameraFormatKey=windowsCamera.nativeMode()?"camera/windowsNativeFormat":"camera/windowsFormat";
        virtualCameraFormat->setCurrentIndex(qBound(0,QSettings().value(cameraFormatKey,0).toInt(),virtualCameraFormat->count()-1));
        virtualCameraStatus->setWordWrap(true);virtualCameraStatus->setTextFormat(Qt::PlainText);
        virtualCameraStatus->setText(windowsCamera.registrationStatus());
        routing->addRow(virtualCameraEnabled);routing->addRow(windowsCamera.nativeMode()?"Preferred camera quality":"Virtual camera format",virtualCameraFormat);
        routing->addRow("Camera status",virtualCameraStatus);
        virtualCameraDiagnostics->setWordWrap(true);virtualCameraDiagnostics->setTextFormat(Qt::PlainText);virtualCameraDiagnostics->setTextInteractionFlags(Qt::TextSelectableByMouse);
        routing->addRow("Virtual camera diagnostics",virtualCameraDiagnostics);
        auto *copyDiagnostics=new QPushButton("Copy camera diagnostics");routing->addRow(copyDiagnostics);
        connect(copyDiagnostics,&QPushButton::clicked,this,[this]{QApplication::clipboard()->setText(virtualCameraStatus->text()+"\n"+virtualCameraDiagnostics->text()+"\n"+windowsCamera.endpointStatus()+"\nEndpoint: "+windowsCamera.symbolicLink()+"\n"+cameraProbeStatus->text());});
        auto *probeButton=new QPushButton("Test actual virtual camera");routing->addRow(probeButton);
        cameraProbeStatus->setWordWrap(true);cameraProbeStatus->setTextFormat(Qt::PlainText);cameraProbeStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
        cameraProbeStatus->setText("Close other camera clients before testing. Native capture test does not save video.");routing->addRow(cameraProbeStatus);
        cameraProbe.setProcessChannelMode(QProcess::MergedChannels);
        cameraProbeTimeout.setSingleShot(true);
        connect(&cameraProbe,&QProcess::readyRead,this,[this]{
            cameraProbeLog+=cameraProbe.readAll();
            if(cameraProbeLog.size()>16384)cameraProbeLog=cameraProbeLog.right(16384);
            cameraProbeStatus->setText(QString::fromUtf8(cameraProbeLog));
        });
        connect(&cameraProbeTimeout,&QTimer::timeout,this,[this]{
            cameraProbeLog+="\nCapture test timed out at the last recorded stage.\n";cameraProbe.kill();
        });
        connect(&cameraProbe,&QProcess::errorOccurred,this,[this,probeButton](QProcess::ProcessError error){
            if(error==QProcess::FailedToStart){cameraProbeTimeout.stop();probeButton->setEnabled(true);cameraProbeStatus->setText("Capture test failed to launch: "+cameraProbe.errorString());}
        });
        connect(&cameraProbe,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this,probeButton](int code,QProcess::ExitStatus state){
            cameraProbeTimeout.stop();probeButton->setEnabled(true);
            cameraProbeLog+=cameraProbe.readAll();
            const auto s=windowsCamera.diagnostics();
            const auto delta=s.transferred>=probeTransfers?s.transferred-probeTransfers:0;
            cameraProbeStatus->setText(QString::fromUtf8(cameraProbeLog)+QString("\nExit: %1 · broker transfers during test: %2\n%3")
                .arg(code).arg(delta).arg(state==QProcess::NormalExit&&code==0?
                (delta?"Camera samples and broker traffic observed.":"Samples received, but no broker transfers observed."):
                "Capture test did not complete successfully."));
        });
        connect(probeButton,&QPushButton::clicked,this,[this,probeButton]{
            if(!windowsCamera.active()||!windowsCamera.nativeMode()||windowsCamera.symbolicLink().isEmpty()){
                cameraProbeStatus->setText("Start native virtual camera first. "+windowsCamera.endpointStatus());return;
            }
            if(cameraProbe.state()!=QProcess::NotRunning)return;
            cameraProbeLog.clear();probeTransfers=windowsCamera.diagnostics().transferred;
            cameraProbeStatus->setText("Opening exact camera endpoint...");probeButton->setEnabled(false);
            cameraProbe.start(QCoreApplication::applicationDirPath()+"/camrelay_camera_probe.exe",{windowsCamera.symbolicLink()});
            cameraProbeTimeout.start(12000);
        });
        auto *runtimeHint=new QLabel("Native mode: change preferred frame quality while listening. The receiving app controls its negotiated output format; reconnect its camera if you need a different output resolution/FPS. DirectShow requires stopping.");runtimeHint->setWordWrap(true);routing->addRow(runtimeHint);
        connect(virtualCameraEnabled,&QCheckBox::toggled,this,[](bool enabled){QSettings().setValue("camera/windowsEnabled",enabled);});
        connect(virtualCameraFormat,&QComboBox::currentIndexChanged,this,[this,cameraFormatKey](int index){
            if(windowsCamera.active()&&!windowsCamera.runtimeFormat(virtualCameraFormat->currentData().toSize()))return;
            QSettings().setValue(cameraFormatKey,index);
            sourceRateClock.invalidate();highRatePreviewClock.invalidate();sourceRateFrames=0;
            if(windowsCamera.active())virtualCameraStatus->setText("Preferred quality updated: "+virtualCameraFormat->currentText()+"; camera remains active");
        });
        connect(&cameraStatsTimer,&QTimer::timeout,this,[this]{
            if(!windowsCamera.nativeMode()){virtualCameraDiagnostics->setText("DirectShow compatibility: native broker diagnostics unavailable.");return;}
            if(!windowsCamera.active()){
                virtualCameraDiagnostics->setText("Native camera inactive. Start listening with the virtual camera enabled.");
                lastPublished=lastDelivered=lastFreshDelivered=lastStatsTick=0;return;
            }
            const auto s=windowsCamera.diagnostics();
            const auto now=GetTickCount64();
            const double interval=lastStatsTick&&now>lastStatsTick?(now-lastStatsTick)/1000.0:0;
            const double input=interval>0&&s.published>=lastPublished?(s.published-lastPublished)/interval:0;
            const double output=interval>0&&s.delivered>=lastDelivered?(s.delivered-lastDelivered)/interval:0;
            const double live=interval>0&&s.freshDelivered>=lastFreshDelivered?(s.freshDelivered-lastFreshDelivered)/interval:0;
            lastStatsTick=now;lastPublished=s.published;lastDelivered=s.delivered;lastFreshDelivered=s.freshDelivered;
            const QString route=s.route==camrelay_pipe::routeClient?"client session":s.route==camrelay_pipe::routeOwn?"local session":s.route==camrelay_pipe::routeConsole?"active console fallback":s.route==camrelay_pipe::routeDeferred?"broker-verified client session":"none";
            const QString state=!s.lastRequest||now-s.lastRequest>3000?"No recent native source requests":
                s.sourceResult==camrelay_pipe::resultDelivered?"Native source queued samples":
                s.sourceResult==camrelay_pipe::resultReadFailed?"Native source read failed":
                s.sourceResult==camrelay_pipe::resultConvertFailed?"Native sample conversion failed":
                s.sourceResult==camrelay_pipe::resultQueueFailed?"Native sample queue failed":"Waiting for first acknowledged sample";
            virtualCameraDiagnostics->setText(QString("%1\nBroker session %2 · reader PID %3 / session %4 · %5\nNegotiated %6×%7 @ %8 FPS (%9)\nPublished %10 FPS · queued %11 FPS · fresh queued %12 FPS\nConnections %13 · requests %14 · transfers %15 · acknowledged samples %16\nBroker Win32 error %17 · source error 0x%18")
                .arg(state).arg(s.session).arg(s.clientPid).arg(s.clientSession).arg(route)
                .arg(s.w).arg(s.h).arg(s.fps).arg(s.format==camrelay_pipe::fmtNv12?"NV12":s.format==camrelay_pipe::fmtRgb?"RGB32":"none")
                .arg(input,0,'f',1).arg(output,0,'f',1).arg(live,0,'f',1)
                .arg(s.connections).arg(s.requests).arg(s.transferred).arg(s.delivered).arg(s.error).arg(s.sourceError,8,16,QChar('0'))+"\n"+windowsCamera.endpointStatus()+"\nEndpoint: "+windowsCamera.symbolicLink());
        });
        cameraStatsTimer.start(1000);
        connect(systemAudio,&QCheckBox::toggled,this,[this](bool active){inputs->setEnabled(!active&&!listener.isListening());});
        inputs->setEnabled(false);
#endif
        h264Path->setPlaceholderText("Optional OpenH264 2.7.0 library");
        auto *h264Row=new QWidget;auto *h264Layout=new QHBoxLayout(h264Row);h264Layout->setContentsMargins(0,0,0,0);
        h264Layout->addWidget(h264Path,1);h264Layout->addWidget(browseH264);
        routing->addRow("Experimental H.264 decoder",h264Row);
        connect(browseH264,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(this,"Select trusted OpenH264 2.7.0 library");
            if(!path.isEmpty())h264Path->setText(path);
        });
        mediaInfo->setWordWrap(true);routing->addRow(mediaInfo);
#ifdef Q_OS_LINUX
        videoNode->setPlaceholderText("Empty = preview only");
        const auto detected=VirtualCamera::findCamRelayDevice();
        videoNode->setText(QSettings().value("camera/linuxDevice",detected).toString());
        auto *detectCamera=new QPushButton("Detect CamRelay webcam");
        auto *cameraStatus=label(detected.isEmpty()?"No accessible CamRelay virtual webcam found. Run the Arch installer or configure v4l2loopback.":"Detected "+detected,"muted");
        routing->addRow("System webcam device",videoNode);routing->addRow(detectCamera);routing->addRow(cameraStatus);
        connect(videoNode,&QLineEdit::editingFinished,this,[this]{QSettings().setValue("camera/linuxDevice",videoNode->text().trimmed());});
        connect(detectCamera,&QPushButton::clicked,this,[this,cameraStatus]{
            if(listener.isListening()){cameraStatus->setText("Stop listening before changing the webcam device.");return;}
            const auto path=VirtualCamera::findCamRelayDevice();
            if(path.isEmpty()){cameraStatus->setText("No accessible CamRelay loopback device. Check driver and permissions.");return;}
            videoNode->setText(path);QSettings().setValue("camera/linuxDevice",path);cameraStatus->setText("Detected "+path);
        });
#endif
        auto *shell=new QHBoxLayout;shell->setSpacing(16);
        auto *navigation=new QFrame;role(navigation,"card");navigation->setFixedWidth(158);
        auto *nav=new QVBoxLayout(navigation);nav->setContentsMargins(10,12,10,12);nav->setSpacing(5);
        nav->addWidget(label("WORKSPACE","muted"));
        auto *pages=new QStackedWidget;
        auto *group=new QButtonGroup(this);group->setExclusive(true);
        auto navButton=[&](const QString &name,int index){
            auto *b=new QPushButton(name);role(b,"nav");b->setCheckable(true);group->addButton(b,index);
            nav->addWidget(b);connect(b,&QPushButton::clicked,pages,[pages,index]{pages->setCurrentIndex(index);});return b;
        };
        auto *home=navButton("Overview",0);navButton("Media devices",1);navButton("Security",2);home->setChecked(true);
        nav->addStretch();
        auto *developer=new QPushButton("About & Updates");role(developer,"nav");
        nav->addWidget(developer);
        connect(developer,&QPushButton::clicked,this,[this]{
            QMessageBox dialog(this);dialog.setWindowTitle("About CamRelay");dialog.setTextFormat(Qt::PlainText);
            dialog.setText("CamRelay "+QString(CAMRELAY_VERSION)+"\nNative local media relay\n\nDeveloper: Anshul Chauhan\nGitHub: Anshul-sys32");
            auto *updates=dialog.addButton("Check for updates",QMessageBox::ActionRole);
            auto *profile=dialog.addButton("Open GitHub profile",QMessageBox::ActionRole);
            auto *support=dialog.addButton("Buy me a coffee",QMessageBox::ActionRole);
            dialog.addButton(QMessageBox::Close);dialog.exec();
            if(dialog.clickedButton()==updates){
                camrelay_update::Dialog updater(this,[this]{return listener.isListening();});
                updater.exec();
                if(updater.launched()){quitting=true;stopAll();QApplication::quit();}
            }
            if(dialog.clickedButton()==profile&&!QDesktopServices::openUrl(QUrl("https://github.com/Anshul-sys32")))
                QMessageBox::information(this,"GitHub profile","https://github.com/Anshul-sys32");
            if(dialog.clickedButton()==support&&!QDesktopServices::openUrl(QUrl("https://support.anshulchauhan405405.workers.dev/")))
                QMessageBox::information(this,"Support the developer","https://support.anshulchauhan405405.workers.dev/");
        });
        nav->addWidget(label("LOCAL NETWORK\nNo cloud account","muted"));
        shell->addWidget(navigation);
        auto card=[&](QLayout *content){auto *w=new QFrame;role(w,"card");w->setLayout(content);return w;};
        auto scrollPage=[&](QWidget *page){auto *scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(page);return scroll;};
        auto *dashboard=new QWidget;auto *dash=new QVBoxLayout(dashboard);dash->setContentsMargins(0,0,0,0);dash->setSpacing(12);
        auto *mediaRow=new QHBoxLayout;mediaRow->setSpacing(10);
        auto modeCard=[&](const QString &name,const QString &desc,QLabel *state){
            auto *col=new QVBoxLayout;col->setContentsMargins(14,12,14,12);col->setSpacing(6);
            col->addWidget(label(name,"heading"));col->addWidget(label(desc,"muted"));role(state,"chip");col->addWidget(state,0,Qt::AlignLeft);
            mediaRow->addWidget(card(col),1);
        };
        modeCard("Microphone","Phone → PC",micState);modeCard("Camera","Phone → PC",camState);modeCard("Speaker","PC → phone",speakerState);
        dash->addLayout(mediaRow);
        auto *mainRow=new QHBoxLayout;mainRow->setSpacing(12);
        auto *viewLayout=new QVBoxLayout;viewLayout->setContentsMargins(14,14,14,14);viewLayout->setSpacing(10);
        viewLayout->addWidget(label("Live preview","heading"));
        auto *orientationBar=new QHBoxLayout;
        auto *rotateLeft=new QPushButton("↶ 90°"),*rotateRight=new QPushButton("↷ 90°");
        rotateLeft->setToolTip("Rotate camera 90 degrees counterclockwise");
        rotateRight->setToolTip("Rotate camera 90 degrees clockwise");
        rotateLeft->setAccessibleName("Rotate camera counterclockwise");
        rotateRight->setAccessibleName("Rotate camera clockwise");
        rotationSelector->setAccessibleName("Camera rotation");
        for(int angle:{0,90,180,270})rotationSelector->addItem(QString::number(angle)+"°",angle);
        const int savedAngle=QSettings().value("camera/rotation",0).toInt();
        const int rotationIndex=rotationSelector->findData(savedAngle);
        rotationSelector->setCurrentIndex(rotationIndex<0?0:rotationIndex);
        cameraRotation=rotationSelector->currentData().toInt();
        cameraMirrored=QSettings().value("camera/mirror",false).toBool();
        mirrorCamera->setChecked(cameraMirrored);
        mirrorCamera->setToolTip("Flip the rotated camera image horizontally");
        orientationBar->addWidget(rotateLeft);orientationBar->addWidget(rotationSelector,1);orientationBar->addWidget(rotateRight);
        viewLayout->addLayout(orientationBar);
        viewLayout->addWidget(mirrorCamera);
        connect(rotateLeft,&QPushButton::clicked,this,[this]{rotationSelector->setCurrentIndex((rotationSelector->currentIndex()+3)%4);});
        connect(rotateRight,&QPushButton::clicked,this,[this]{rotationSelector->setCurrentIndex((rotationSelector->currentIndex()+1)%4);});
        connect(rotationSelector,&QComboBox::currentIndexChanged,this,[this](int){
            cameraRotation=rotationSelector->currentData().toInt();
            QSettings().setValue("camera/rotation",cameraRotation);refreshCameraPreview();
        });
        connect(mirrorCamera,&QCheckBox::toggled,this,[this](bool enabled){
            cameraMirrored=enabled;QSettings().setValue("camera/mirror",enabled);refreshCameraPreview();
        });
        preview->setObjectName("preview");preview->setMinimumSize(220,220);preview->setAlignment(Qt::AlignCenter);
        preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);preview->installEventFilter(this);viewLayout->addWidget(preview,1);
        viewLayout->addWidget(label("Rotation and mirror apply to preview and virtual camera output.","muted"));
        mainRow->addWidget(card(viewLayout),3);
        auto *connection=card(form);mainRow->addWidget(connection,2);
        dash->addLayout(mainRow,1);
        pages->addWidget(scrollPage(dashboard));
        for(auto *panel:{routing,security}){
            auto *settingsPage=new QWidget;auto *column=new QVBoxLayout(settingsPage);column->setContentsMargins(0,0,0,0);
            column->addWidget(card(panel));column->addStretch();pages->addWidget(scrollPage(settingsPage));
        }
        shell->addWidget(pages,1);layout->addLayout(shell,1);
        auto *footer=new QHBoxLayout;footer->setSpacing(10);role(status,"status");
        status->setWordWrap(true);status->setTextFormat(Qt::PlainText);footer->addWidget(status,1);
        role(startButton,"primary");role(stopButton,"danger");stopButton->setText("Stop");
        footer->addWidget(stopButton);footer->addWidget(startButton);layout->addLayout(footer);
        applyTheme();
        startButton->setDefault(true);
        stopButton->setEnabled(false);
        listener.accept=[this](qintptr fd){accept(fd);};
        connect(startButton,&QPushButton::clicked,this,[this]{begin();});
        connect(stopButton,&QPushButton::clicked,this,[this]{stopAll();});
        connect(&heartbeat,&QTimer::timeout,this,[this]{if(!client)return;if(lastRx.elapsed()>15000||(!authenticated&&authAge.elapsed()>10000)){disconnectClient();return;}if(authenticated)send(6);});
        connect(&tokenTimer,&QTimer::timeout,this,[this]{if(listener.isListening()&&!authenticated){closeQr();renewToken();}});
        connect(&pump,&QTimer::timeout,this,[this]{
#ifdef Q_OS_WIN
            if(loopback.active()){
                QByteArray captured;
                if(!loopback.poll(captured)){const auto reason=loopback.error();disconnectClient();updateStatus(reason);return;}
                queueCaptured(captured);
            }
#endif
            if(!sinkIo||audioPending.isEmpty()||!sinkFormat.isValid())return;
            const qsizetype frameBytes=qsizetype(sinkFormat.channelCount())*
                (sinkFormat.sampleFormat()==QAudioFormat::UInt8?1:
                 sinkFormat.sampleFormat()==QAudioFormat::Int16?2:4);
            auto n=qMin<qsizetype>(audioPending.size(),sink->bytesFree());n-=n%frameBytes;
            if(n>0){auto written=sinkIo->write(audioPending.constData(),n);if(written>0)audioPending.remove(0,written-written%frameBytes);}
        });
        tray.setIcon(QApplication::windowIcon());
        auto *showAction=trayMenu.addAction("Open CamRelay");
        auto *stopAction=trayMenu.addAction("Stop streaming");
        auto *quitAction=trayMenu.addAction("Quit");
        connect(showAction,&QAction::triggered,this,[this]{showNormal();raise();activateWindow();});
        connect(stopAction,&QAction::triggered,this,[this]{stopAll();});
        connect(quitAction,&QAction::triggered,this,[this]{quitting=true;stopAll();QApplication::quit();});
        tray.setContextMenu(&trayMenu);
        if(QSystemTrayIcon::isSystemTrayAvailable()){
            tray.show();
            connect(&tray,&QSystemTrayIcon::activated,this,[this](auto reason){if(reason==QSystemTrayIcon::Trigger){showNormal();raise();activateWindow();}});
        }else{auto *hint=new QLabel("No tray available. Minimize to keep running; closing stops streaming.");layout->addWidget(hint);}
    }
    ~Window() override {stopAll();}
};
int main(int argc,char **argv){QApplication app(argc,argv);app.setStyle("Fusion");app.setOrganizationName("CamRelay");app.setApplicationName("CamRelay");app.setApplicationVersion(CAMRELAY_VERSION);
#ifdef Q_OS_WIN
camrelay_update::cleanup();
#endif
app.setWindowIcon(camrelayAppIcon());Window window;window.show();return app.exec();}
