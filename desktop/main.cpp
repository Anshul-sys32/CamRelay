#include <QtWidgets>
#include <QtNetwork>
#include <QtMultimedia>
#include <QtEndian>
#include <functional>
#include <memory>
#include "discovery.h"
#include "pairingqr.h"
#include "opus_codec.h"
#include "h264_decoder.h"
#include "identity.h"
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
        QImage rgb=image.scaled(width,height,Qt::IgnoreAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_RGB888);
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
    QLabel *status=new QLabel("Stopped"), *preview=new QLabel("Camera preview");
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
    QLineEdit *softcamPath=new QLineEdit;
    QPushButton *browseSoftcam=new QPushButton("Browse…");
#endif
    QList<QAudioDevice> outputDevices,inputDevices;
    std::unique_ptr<QAudioSink> sink;
    std::unique_ptr<QAudioSource> source;
    QIODevice *sinkIo=nullptr;
#ifdef Q_OS_LINUX
    VirtualCamera virtualCamera;
#endif
    void updateTrust(){trustStatus->setText(rememberedHash.isEmpty()?"No remembered phone":"One phone remembered");forget->setEnabled(!rememberedHash.isEmpty());}
    void closeQr(){if(qrDialog)qrDialog->close();}
    void renewToken(){token=randomToken();pairToken->setText(QString::fromLatin1(token));}
    void updateStatus(const QString &s){status->setText(s);tray.setToolTip("CamRelay: "+s);}
    void send(quint8 type,const QByteArray &data={}){
        if(!client||!client->isEncrypted())return;
        if(type==4&&client->bytesToWrite()>=19200)return; // Drop stale speaker audio under backpressure.
        if(client->bytesToWrite()>256*1024){client->disconnectFromHost();return;}
        client->write(frame(type,data));
    }
    void stopMedia(){
        pump.stop();
#ifdef Q_OS_WIN
        loopback.stop();windowsCamera.stop();
#endif
        if(source) source->stop();
        if(sink) sink->stop();
        source.reset();sink.reset();sinkIo=nullptr;
        opusEncoder.reset();opusDecoder.reset();h264Decoder.stop();
        audioPending.clear();capturePending.clear();
#ifdef Q_OS_LINUX
        virtualCamera.closeDevice();
#endif
        preview->clear();preview->setText("Camera preview");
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
        softcamPath->setEnabled(true);browseSoftcam->setEnabled(true);
#endif
        updateStatus("Stopped");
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
            if(outputs->currentIndex()<0)return false;
            auto d=outputDevices.at(outputs->currentIndex());if(!d.isFormatSupported(f))return false;
            sink=std::make_unique<QAudioSink>(d,f);sink->setBufferSize(9600);sinkIo=sink->start();if(!sinkIo)return false;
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
        if((modes&2)&&!videoNode->text().isEmpty()&&!virtualCamera.openDevice(videoNode->text()))return false;
#endif
#ifdef Q_OS_WIN
        if((modes&2)&&!softcamPath->text().trimmed().isEmpty()&&!windowsCamera.start(softcamPath->text().trimmed())){mediaError=windowsCamera.error();return false;}
#endif
        return true;
    }
    void publishFrame(const QImage &image){
        if(isVisible())preview->setPixmap(QPixmap::fromImage(image).scaled(preview->size(),Qt::KeepAspectRatio,Qt::SmoothTransformation));
#ifdef Q_OS_WIN
        windowsCamera.push(image);
#endif
#ifdef Q_OS_LINUX
        if(!videoNode->text().isEmpty()&&!virtualCamera.push(image))disconnectClient();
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
            if(audioPending.size()+pcm.size()>AudioLimit)audioPending.clear();
            audioPending+=pcm;return;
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
        pin->setText(QString::fromLatin1(cert.digest(QCryptographicHash::Sha256).toHex()));
        renewToken();tokenTimer.start(120000);
        startButton->setEnabled(false);stopButton->setEnabled(true);
        for(auto *w:{static_cast<QWidget*>(certificate),static_cast<QWidget*>(privateKey),static_cast<QWidget*>(outputs),static_cast<QWidget*>(inputs),static_cast<QWidget*>(allowSpeaker),static_cast<QWidget*>(videoNode)})w->setEnabled(false);
        showQr->setEnabled(true);generateIdentity->setEnabled(false);h264Path->setEnabled(false);browseH264->setEnabled(false);
#ifdef Q_OS_WIN
        systemAudio->setEnabled(false);softcamPath->setEnabled(false);browseSoftcam->setEnabled(false);
#endif
        const bool found=discovery.start();
        updateStatus(found ? "Listening on TCP 8443; LAN discovery active" : "Listening on TCP 8443; discovery unavailable (manual IP works)");
    }
protected:
    void closeEvent(QCloseEvent *event) override {
        if(!quitting&&tray.isVisible()){hide();event->ignore();}
        else {stopAll();event->accept();}
    }
public:
    Window(){
        setWindowTitle("CamRelay");resize(780,760);setMinimumSize(480,540);
        auto *layout=new QVBoxLayout(this);layout->setContentsMargins(20,18,20,18);layout->setSpacing(12);
        auto *title=new QLabel("CamRelay");QFont heading=title->font();heading.setPointSize(24);heading.setBold(true);title->setFont(heading);
        auto *subtitle=new QLabel("Local media relay  •  Android to desktop");layout->addWidget(title);layout->addWidget(subtitle);
        auto *form=new QFormLayout;auto *routing=new QFormLayout;auto *security=new QFormLayout;
        for(auto *panel:{form,routing,security}){panel->setRowWrapPolicy(QFormLayout::WrapLongRows);panel->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);panel->setSpacing(12);panel->setContentsMargins(16,16,16,16);}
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
        form->addRow("PC IPv4 addresses",new QLabel(addresses.join(", ")));
        nearbyPhones->setTextFormat(Qt::PlainText);nearbyPhones->setWordWrap(true);
        form->addRow("Nearby phones (unverified)",nearbyPhones);
        discovery.changed=[this](const QString &text){nearbyPhones->setText(text);};
        discovery.busy=[this]{return client!=nullptr;};
        rememberedHash=QSettings().value("pairing/phoneHash").toByteArray();if(rememberedHash.size()!=32)rememberedHash.clear();
        rememberPhone->setChecked(true);updateTrust();showQr->setEnabled(false);
        form->addRow(rememberPhone);form->addRow(trustStatus,forget);form->addRow(showQr);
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
        form->addRow(generateIdentity);
        security->addRow("TLS certificate",certificate);security->addRow("RSA private key",privateKey);
        security->addRow("SHA-256 certificate pin",pin);security->addRow("Pairing token",pairToken);security->addRow(reveal);
        routing->addRow("Phone mic output",outputs);routing->addRow("PC audio input",inputs);routing->addRow(allowSpeaker);
#ifdef Q_OS_WIN
        routing->addRow(systemAudio);systemAudio->setChecked(true);
        softcamPath->setPlaceholderText("Optional x64 softcam.dll (preview only if blank)");
        auto *cameraRow=new QWidget;auto *cameraLayout=new QHBoxLayout(cameraRow);cameraLayout->setContentsMargins(0,0,0,0);
        cameraLayout->addWidget(softcamPath,1);cameraLayout->addWidget(browseSoftcam);
        routing->addRow("DirectShow camera",cameraRow);
        connect(browseSoftcam,&QPushButton::clicked,this,[this]{
            const auto path=QFileDialog::getOpenFileName(this,"Select trusted Softcam DLL",QString(),"Softcam (softcam.dll)");
            if(!path.isEmpty())softcamPath->setText(path);
        });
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
        videoNode->setPlaceholderText("/dev/video10 (optional)");routing->addRow("v4l2loopback device",videoNode);
#endif
        auto *tabs=new QTabWidget;
        auto tab=[tabs](QFormLayout *panel,const QString &name){
            auto *page=new QWidget;page->setLayout(panel);
            auto *scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(page);
            tabs->addTab(scroll,name);
        };
        tab(form,"Connect");tab(routing,"Media devices");tab(security,"Advanced security");
        layout->addWidget(tabs,2);
        auto *actions=new QHBoxLayout;actions->addWidget(startButton,1);actions->addWidget(stopButton,1);
        layout->addLayout(actions);status->setWordWrap(true);status->setTextFormat(Qt::PlainText);
        QFont statusFont=status->font();statusFont.setBold(true);status->setFont(statusFont);layout->addWidget(status);
        auto *previewGroup=new QGroupBox("Live camera preview");auto *previewLayout=new QVBoxLayout(previewGroup);
        preview->setMinimumSize(240,160);preview->setAlignment(Qt::AlignCenter);
        preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);previewLayout->addWidget(preview);layout->addWidget(previewGroup,2);
        setStyleSheet("QPushButton { padding: 8px 12px; } QLineEdit, QComboBox { min-height: 28px; } QTabBar::tab { padding: 9px 14px; }");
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
            if(!sinkIo||audioPending.isEmpty())return;
            auto n=qMin<qsizetype>(audioPending.size(),sink->bytesFree());n-=n%2;
            if(n>0){auto written=sinkIo->write(audioPending.constData(),n);if(written>0)audioPending.remove(0,written);}
        });
        tray.setIcon(style()->standardIcon(QStyle::SP_ComputerIcon));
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
int main(int argc,char **argv){QApplication app(argc,argv);app.setOrganizationName("CamRelay");app.setApplicationName("CamRelay");Window window;window.show();return app.exec();}
