#pragma once
#include <QtCore>
#include <QtNetwork>
#include <functional>

class LanDiscovery {
    static constexpr quint16 Port=8444;
    static constexpr qint64 Expiry=12000;
    struct Phone { QString name; qint64 seen; };
    QUdpSocket socket;
    QTimer timer;
    QElapsedTimer clock;
    QHash<QString,Phone> phones;
    QString computer;
    QString lastLabel;
    static QString safeName(QString name) {
        name.remove(QRegularExpression("[\\p{C}]"));
        return name.trimmed().left(48);
    }
    void publish() {
        QStringList rows;
        for(auto it=phones.cbegin();it!=phones.cend();++it)
            rows << it.value().name+" ("+it.key()+")";
        rows.sort(Qt::CaseInsensitive);
        const QString text=rows.isEmpty()?QString("Waiting for nearby phones…"):rows.join("\n");
        if(text!=lastLabel){lastLabel=text;if(changed)changed(text);}
    }
    void expire() {
        const auto now=clock.elapsed();
        for(auto it=phones.begin();it!=phones.end();){
            if(now-it.value().seen>Expiry)it=phones.erase(it);else ++it;
        }
        publish();
    }
    void receive() {
        // Cap work per event-loop iteration and reject large/invalid datagrams.
        for(int count=0;count<64&&socket.hasPendingDatagrams();++count) {
            auto datagram=socket.receiveDatagram(1024);
            if(!datagram.isValid()||datagram.data().size()>=1024||
               datagram.senderAddress().protocol()!=QAbstractSocket::IPv4Protocol||
               datagram.senderAddress().isMulticast()||datagram.senderPort()==0)continue;
            auto parsed=QJsonDocument::fromJson(datagram.data());
            if(!parsed.isObject())continue;
            auto msg=parsed.object();
            const auto nonce=msg.value("nonce").toString();
            if(msg.value("protocol").toString()!="camrelay/1"||msg.value("type").toString()!="discover"||
               !QRegularExpression("^[0-9a-f]{32}$").match(nonce).hasMatch())continue;
            auto name=safeName(msg.value("name").toString());
            if(name.isEmpty())name="Android phone";
            const auto ip=datagram.senderAddress().toString();
            const auto now=clock.elapsed();
            if(phones.contains(ip)&&now-phones.value(ip).seen<750)continue;
            if(!phones.contains(ip)&&phones.size()>=64)continue;
            phones.insert(ip,{name,now});
            QJsonObject response{{"protocol","camrelay/1"},{"type","offer"},{"nonce",nonce},
                {"name",computer},{"port",8443},{"busy",busy?busy():false}};
            socket.writeDatagram(QJsonDocument(response).toJson(QJsonDocument::Compact),
                                 datagram.senderAddress(),datagram.senderPort());
        }
        publish();
        if(socket.hasPendingDatagrams())QTimer::singleShot(0,&socket,[this]{if(socket.isOpen())receive();});
    }
public:
    std::function<void(const QString&)> changed;
    std::function<bool()> busy;
    LanDiscovery(){
        QObject::connect(&socket,&QUdpSocket::readyRead,&socket,[this]{receive();});
        QObject::connect(&timer,&QTimer::timeout,&socket,[this]{expire();});
    }
    bool start(){
        stop();computer=safeName(QHostInfo::localHostName());
        if(computer.isEmpty())computer="CamRelay PC";
        if(!socket.bind(QHostAddress::AnyIPv4,Port,QAbstractSocket::DontShareAddress)){
            if(changed)changed("Discovery port unavailable; enter IP manually.");
            return false;
        }
        clock.start();timer.start(1000);publish();return true;
    }
    void stop(){timer.stop();socket.close();phones.clear();lastLabel.clear();}
};
