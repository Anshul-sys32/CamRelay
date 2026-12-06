#pragma once
#include <QtGui>

inline QIcon camrelayAppIcon(){
    QIcon icon;
    for(int size:{16,24,32,48,64,128,256}){
        QPixmap pixmap(size,size);pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);
        p.scale(size/128.0,size/128.0);p.setPen(Qt::NoPen);
        p.setBrush(QColor("#123438"));p.drawRoundedRect(QRectF(0,0,128,128),26,26);
        p.setBrush(QColor("#91E0D3"));p.drawRoundedRect(QRectF(24,37,57,54),12,12);
        QPolygonF lens;lens<<QPointF(80,53)<<QPointF(105,38)<<QPointF(105,90)<<QPointF(80,75);
        p.drawPolygon(lens);
        p.setBrush(QColor("#123438"));p.drawEllipse(QPointF(53,64),15,15);
        p.setBrush(QColor("#F0F9F7"));p.drawEllipse(QPointF(53,64),8,8);
        p.end();icon.addPixmap(pixmap);
    }
    return icon;
}
