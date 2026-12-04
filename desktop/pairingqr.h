#pragma once
#include <QtWidgets>
#include <QtCore>
#include "qrcodegen.hpp"

inline QDialog *showPairingQr(QWidget *parent,const QString &host,const QString &pin,const QString &token){
    QJsonObject payload{{"protocol","camrelay/pair/1"},{"host",host},{"pin",pin},{"token",token}};
    const auto bytes=QJsonDocument(payload).toJson(QJsonDocument::Compact);
    const auto qr=qrcodegen::QrCode::encodeText(bytes.constData(),qrcodegen::QrCode::Ecc::MEDIUM);
    const int scale=6,quiet=4,side=(qr.getSize()+2*quiet)*scale;
    QImage image(side,side,QImage::Format_RGB32);image.fill(Qt::white);
    QPainter painter(&image);painter.setPen(Qt::NoPen);painter.setBrush(Qt::black);
    for(int y=0;y<qr.getSize();++y)for(int x=0;x<qr.getSize();++x)
        if(qr.getModule(x,y))painter.drawRect((x+quiet)*scale,(y+quiet)*scale,scale,scale);
    painter.end();
    auto *dialog=new QDialog(parent);dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Pair CamRelay");dialog->setWindowModality(Qt::WindowModal);
    auto *layout=new QVBoxLayout(dialog);
    auto *notice=new QLabel("Scan in CamRelay on your phone. This QR contains a secret; do not share or photograph it.");
    notice->setWordWrap(true);layout->addWidget(notice);
    auto *label=new QLabel;label->setPixmap(QPixmap::fromImage(image));label->setAlignment(Qt::AlignCenter);layout->addWidget(label);
    auto *close=new QPushButton("Close");layout->addWidget(close);QObject::connect(close,&QPushButton::clicked,dialog,&QDialog::close);
    QTimer::singleShot(60000,dialog,&QDialog::close);
    dialog->show();return dialog;
}
