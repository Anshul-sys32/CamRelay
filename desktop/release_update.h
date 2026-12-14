#pragma once
#include <QtCore>
#include <QtNetwork>
#include <QtWidgets>
#include <QDesktopServices>
#include <memory>
#include <functional>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace camrelay_update {
inline const QString base="https://github.com/Anshul-sys32/CamRelay/releases/";
inline const QString installer="CamRelay-Windows-x64-Setup.exe";
inline const QString sums="SHA256SUMS.txt";
inline QVersionNumber version(const QString& tag){
    static const QRegularExpression re("^v?([0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6})$");
    auto match=re.match(tag);
    return match.hasMatch()?QVersionNumber::fromString(match.captured(1)):QVersionNumber();
}
inline bool allowed(const QUrl& u){
    const auto host=u.host().toLower();
    return u.scheme()=="https"&&u.userInfo().isEmpty()&&(u.port()==-1||u.port()==443)&&
        (host=="github.com"||host=="api.github.com"||host.endsWith(".githubusercontent.com"));
}
struct Release {QString tag; qint64 size=0;};
inline Release newest(const QByteArray& data,const QString& current,const QString& asset){
    QJsonParseError err;const auto doc=QJsonDocument::fromJson(data,&err);
    if(err.error!=QJsonParseError::NoError||!doc.isArray())throw std::runtime_error("Invalid GitHub releases response");
    auto best=version(current);Release result;
    if(best.isNull())throw std::runtime_error("Invalid installed version");
    for(const auto& item:doc.array()){
        const auto o=item.toObject();const auto tag=o.value("tag_name").toString();
        const auto v=version(tag);
        if(o.value("draft").toBool()||!tag.startsWith("v")||v.isNull()||QVersionNumber::compare(v,best)<=0)continue;
        qint64 size=0;bool checksum=false;
        for(const auto& a:o.value("assets").toArray()){
            const auto obj=a.toObject();const auto name=obj.value("name").toString();
            if(name==asset)size=qint64(obj.value("size").toDouble());
            if(name==sums)checksum=true;
        }
        if(!asset.isEmpty()&&(!checksum||size<=0||size>512LL*1024*1024))continue;
        best=v;result={tag,size};
    }
    return result;
}
inline QByteArray digest(const QByteArray& data,const QString& asset){
    QByteArray found;const auto name=asset.toUtf8();
    for(auto line:data.split('\n')){
        if(line.endsWith('\r'))line.chop(1);
        if(line.size()!=66+name.size()||line.mid(66)!=name||
           (line.mid(64,2)!="  "&&line.mid(64,2)!=" *"))continue;
        const auto hex=line.left(64).toLower();
        for(char ch:hex)if(!((ch>='0'&&ch<='9')||(ch>='a'&&ch<='f')))return {};
        if(!found.isEmpty())return {};
        found=hex;
    }
    return found;
}
inline QString cacheDir(){
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/updates";
}
inline void cleanup(){
    // Only files created by this updater, never user files or active application files.
    QDir dir(cacheDir());
    for(const auto& name:dir.entryList({"camrelay-update-v*.exe"},QDir::Files|QDir::NoSymLinks)){
        if(version(name.mid(QString("camrelay-update-").size()).chopped(4)).isNull())continue;
        QFile::remove(dir.filePath(name));
    }
}

class Dialog : public QDialog {
    QNetworkAccessManager network;
    QPointer<QNetworkReply> reply;
    QLabel *status=new QLabel;
    QProgressBar *progress=new QProgressBar;
    QPushButton *check=new QPushButton("Check for updates");
    QPushButton *action=new QPushButton("Download & install");
    Release release;
    QByteArray expected;
    QString verified;
    bool installLaunched=false;
    std::function<bool()> busy;
    void idle(const QString& message){
        status->setText(message);progress->hide();check->setEnabled(true);
        action->setEnabled(!release.tag.isEmpty());
    }
    QNetworkReply* request(const QUrl& url){
        QNetworkRequest req(url);
        req.setRawHeader("User-Agent","CamRelay/"+QByteArray(CAMRELAY_VERSION));
        req.setRawHeader("Accept","application/vnd.github+json");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::UserVerifiedRedirectPolicy);
        req.setTransferTimeout(30000);
        auto* r=network.get(req);reply=r;
        connect(r,&QNetworkReply::redirected,this,[r](const QUrl& dest){
            if(allowed(dest))emit r->redirectAllowed();else r->abort();
        });
        // An HTTPS transfer must finish in bounded time even if a server dribbles bytes.
        QTimer::singleShot(10*60*1000,r,[r]{if(r->isRunning())r->abort();});
        return r;
    }
    void fetchMetadata(const QUrl& url,qsizetype limit,std::function<void(QByteArray)> done){
        auto* r=request(url);
        auto bytes=std::make_shared<QByteArray>();
        auto drain=[r,bytes,limit]{
            if(r->bytesAvailable()>limit-bytes->size()){r->abort();return;}
            *bytes+=r->readAll();
        };
        connect(r,&QNetworkReply::readyRead,this,drain);
        connect(r,&QNetworkReply::finished,this,[this,r,bytes,drain,done]{
            drain();reply=nullptr;
            const bool ok=r->error()==QNetworkReply::NoError&&allowed(r->url())&&
                r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200;
            const auto error=r->errorString();r->deleteLater();
            if(!ok){idle("Update check failed: "+error);return;}
            done(*bytes);
        });
    }
    void beginCheck(){
        release={};expected.clear();verified.clear();
        check->setEnabled(false);action->setEnabled(false);progress->setRange(0,0);progress->show();
        status->setText("Checking GitHub releases…");
        fetchMetadata(QUrl("https://api.github.com/repos/Anshul-sys32/CamRelay/releases?per_page=50"),2*1024*1024,[this](QByteArray data){
            try{
#ifdef Q_OS_WIN
                release=newest(data,CAMRELAY_VERSION,installer);
#else
                release=newest(data,CAMRELAY_VERSION,QString());
#endif
                if(release.tag.isEmpty())idle("You're up to date.");
                else idle("Update available: "+release.tag+" (includes experimental releases).");
            }catch(const std::exception& e){idle(QString::fromUtf8(e.what()));}
        });
    }
#ifdef Q_OS_WIN
    void launch(){
        if(busy()){idle("Stop listening/streaming before installing the update.");return;}
        if(verified.isEmpty()||!QFileInfo(verified).isFile()){idle("Downloaded installer is missing. Download again.");verified.clear();return;}
        // Rehash just before execution in case the cache changed after download.
        QFile file(verified);QCryptographicHash hash(QCryptographicHash::Sha256);
        if(!file.open(QIODevice::ReadOnly)||!hash.addData(&file)||hash.result().toHex()!=expected){
            file.close();QFile::remove(verified);verified.clear();idle("Installer verification failed. Download again.");return;
        }
        file.close();
        if(QMessageBox::question(this,"Install CamRelay update",
            "The SHA-256 checksum matches the GitHub release. The Windows installer is unsigned. "
            "Continue only if you trust this release. CamRelay will close, and Setup can relaunch it after installation.")
            !=QMessageBox::Yes){idle("Update downloaded and verified; installation cancelled.");return;}
        const auto native=QDir::toNativeSeparators(verified);
        // Normal interactive Setup: elevation and errors are handled by Windows.
        const auto result=reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",
            reinterpret_cast<LPCWSTR>(native.utf16()),nullptr,nullptr,SW_SHOWNORMAL));
        if(result<=32){idle("Windows could not start Setup. You can retry installation.");return;}
        installLaunched=true;accept();
    }
    void download(){
        if(busy()){idle("Stop listening/streaming before downloading the update.");return;}
        if(!verified.isEmpty()){launch();return;}
        action->setEnabled(false);check->setEnabled(false);progress->setRange(0,0);progress->show();
        status->setText("Reading release checksum…");
        fetchMetadata(QUrl(base+"download/"+release.tag+"/"+sums),128*1024,[this](QByteArray data){
            expected=digest(data,installer);
            if(expected.isEmpty()){idle("Missing or invalid installer SHA-256 checksum.");return;}
            const auto dir=cacheDir();
            if(!QDir().mkpath(dir)){idle("Cannot create update cache.");return;}
            const auto path=QDir(dir).filePath("camrelay-update-"+release.tag+".exe");
            auto file=std::make_shared<QSaveFile>(path);
            file->setDirectWriteFallback(false);
            if(!file->open(QIODevice::WriteOnly)){idle("Cannot write update installer.");return;}
            auto hash=std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
            auto count=std::make_shared<qint64>(0);
            auto failed=std::make_shared<bool>(false);
            auto* r=request(QUrl(base+"download/"+release.tag+"/"+installer));
            status->setText("Downloading "+release.tag+"…");progress->setRange(0,100);
            auto drain=[this,r,file,hash,count,failed]{
                if(*failed)return;
                while(r->bytesAvailable()>0){
                    const auto chunk=r->read(256*1024);
                    if(chunk.isEmpty())break;
                    *count+=chunk.size();
                    if(*count>release.size||file->write(chunk)!=chunk.size()){
                        *failed=true;r->abort();return;
                    }
                    hash->addData(chunk);progress->setValue(int(*count*100/release.size));
                }
            };
            connect(r,&QNetworkReply::readyRead,this,drain);
            connect(r,&QNetworkReply::finished,this,[this,r,file,hash,count,failed,path,drain]{
                drain();reply=nullptr;
                const bool ok=!*failed&&r->error()==QNetworkReply::NoError&&allowed(r->url())&&
                    r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200&&
                    *count==release.size&&hash->result().toHex()==expected;
                r->deleteLater();
                if(!ok||!file->commit()){file->cancelWriting();idle("Download failed or SHA-256 verification did not match.");return;}
                verified=path;idle("Installer downloaded and verified.");launch();
            });
        });
    }
#endif
public:
    Dialog(QWidget* parent,std::function<bool()> isBusy):QDialog(parent),busy(std::move(isBusy)){
        setWindowTitle("CamRelay · About & Updates");resize(440,200);
        auto* layout=new QVBoxLayout(this);
        auto* heading=new QLabel("CamRelay "+QString(CAMRELAY_VERSION));QFont font=heading->font();font.setBold(true);font.setPointSize(font.pointSize()+3);heading->setFont(font);
        layout->addWidget(heading);layout->addWidget(new QLabel("Native local media relay · Anshul Chauhan"));
        status->setWordWrap(true);status->setTextFormat(Qt::PlainText);status->setText("Check GitHub for a newer release.");layout->addWidget(status);
        progress->hide();layout->addWidget(progress);layout->addWidget(check);layout->addWidget(action);
        action->setEnabled(false);
#ifndef Q_OS_WIN
        action->setText("Open release page");
#endif
        auto* close=new QPushButton("Close");layout->addWidget(close);
        connect(close,&QPushButton::clicked,this,&QDialog::reject);
        connect(check,&QPushButton::clicked,this,[this]{beginCheck();});
        connect(action,&QPushButton::clicked,this,[this]{
#ifdef Q_OS_WIN
            download();
#else
            QDesktopServices::openUrl(QUrl(base+"tag/"+release.tag));
#endif
        });
    }
    ~Dialog() override{
        if(reply){reply->disconnect(this);reply->abort();}
    }
    bool launched()const{return installLaunched;}
};
}
