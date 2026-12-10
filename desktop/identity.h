#pragma once
#include <QtCore>
#include <QtNetwork>

struct LocalIdentity {
    QString certificate,key,error;
    bool ok() const {return error.isEmpty()&&!certificate.isEmpty()&&!key.isEmpty();}
};
inline LocalIdentity localIdentity(bool create){
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(root.isEmpty())return {{},{},"No local application-data directory"};
    QDir dir(root);
    const QString cert=dir.filePath("identity-cert.pem"),key=dir.filePath("identity-key.pem");
    const QFileInfo c(cert),k(key);
    if(c.exists()||k.exists()){
        if(!c.isFile()||!k.isFile()||c.isSymLink()||k.isSymLink())
            return {{},{},"Existing identity incomplete or invalid. Back up and inspect it manually; never overwrite a key."};
        return {cert,key,{}};
    }
    if(!create)return {{},{},"No generated identity"};
    if(!QDir().mkpath(root))return {{},{},"Cannot create application-data directory"};
    QString executable;
    QString config;
#ifdef Q_OS_WIN
    const QDir bundled(QCoreApplication::applicationDirPath());
    const QString local=bundled.filePath("openssl.exe");
    if(QFileInfo(local).isFile()){
        executable=local;
        config=bundled.filePath("camrelay-openssl.cnf");
        if(!QFileInfo(config).isFile())return {{},{},"Bundled OpenSSL configuration is missing. Reinstall CamRelay."};
    }
#endif
    if(executable.isEmpty())executable=QStandardPaths::findExecutable("openssl");
    if(executable.isEmpty())return {{},{},
#ifdef Q_OS_WIN
        "OpenSSL executable not found. Reinstall CamRelay using the latest Windows installer, or select existing PEM files."
#else
        "OpenSSL executable not found. Install OpenSSL and add it to PATH, or select existing PEM files."
#endif
    };
    // Generate in a private temporary directory and rename only on success.
    QTemporaryDir work(dir.filePath("identity-XXXXXX"));
    if(!work.isValid())return {{},{},"Cannot create temporary identity directory"};
    const QString tc=work.filePath("cert.pem"),tk=work.filePath("key.pem");
    QProcess process;
    process.setProgram(executable);
    QStringList args{"req","-x509","-newkey","rsa:2048","-sha256","-nodes","-days","365","-keyout",tk,"-out",tc,"-subj","/CN=CamRelay"};
    if(!config.isEmpty()){
        args << "-config" << config;
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("OPENSSL_CONF",config);
        env.remove("OPENSSL_CONF_INCLUDE");
        env.remove("OPENSSL_MODULES");
        process.setProcessEnvironment(env);
    }
    process.setArguments(args);
    process.start();
    if(!process.waitForStarted(3000)||!process.waitForFinished(15000)){
        process.kill();process.waitForFinished(2000);
        return {{},{},"Certificate generation timed out or OpenSSL could not start"};
    }
    if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)
        return {{},{},"OpenSSL certificate generation failed"};
    QFile cf(tc),kf(tk);
    if(!cf.open(QIODevice::ReadOnly)||!kf.open(QIODevice::ReadOnly))return {{},{},"Cannot read generated identity"};
    const QSslCertificate generated(&cf,QSsl::Pem);
    const QSslKey generatedKey(&kf,QSsl::Rsa,QSsl::Pem);
    cf.close();kf.close();
    if(generated.isNull()||generatedKey.isNull())return {{},{},"Generated identity is invalid"};
#ifndef Q_OS_WIN
    if(!QFile::setPermissions(tk,QFileDevice::ReadOwner|QFileDevice::WriteOwner))
        return {{},{},"Cannot restrict private-key permissions"};
#endif
    // Never replace an existing file, including another instance's identity.
    if(!QFile::rename(tk,key))return {{},{},"Cannot save identity key"};
    if(!QFile::rename(tc,cert)){QFile::remove(key);return {{},{},"Cannot save identity certificate"};}
    return {cert,key,{}};
}
