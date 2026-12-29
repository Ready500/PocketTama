#include "pixdevice.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QMediaDevices>
#include <QVideoFrame>
#include <QTransform>

void PixDevice::connectCamera(){
    connect(&surface,&QVideoSink::videoFrameChanged,this,[this](const QVideoFrame &frame){
        if(!camera || !capture || !foreground || paused || !frame.isValid() || process.bytesToWrite()>153600)return;
        auto now=QDateTime::currentMSecsSinceEpoch();
        if(now-lastShot<66 && now>=lastShot)return;
        lastShot=now;
        auto img=frame.toImage();
        if(img.isNull())return;
        // toImage applies the surface format. Apply the per-frame display rotation once.
        const int angle=static_cast<int>(frame.rotation());
        if(angle)img=img.transformed(QTransform().rotate(angle));
        img=img.scaled(320,240,Qt::KeepAspectRatioByExpanding,Qt::FastTransformation);
        img=img.copy((img.width()-320)/2,(img.height()-240)/2,320,240).convertToFormat(QImage::Format_RGB32);
        QByteArray packed(320*240*2,Qt::Uninitialized);
        auto p=reinterpret_cast<uchar*>(packed.data());
        for(int y=0;y<240;y++){
            auto row=reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for(int x=0;x<320;x+=2){
                int u=0,v=0;
                for(int i=0;i<2;i++){
                    auto c=row[x+i];int r=qRed(c),g=qGreen(c),b=qBlue(c);
                    p[i*2]=16+((66*r+129*g+25*b+128)>>8);
                    u+=-38*r-74*g+112*b;v+=112*r-94*g-18*b;
                }
                p[1]=128+((u+256)>>9);p[3]=128+((v+256)>>9);p+=4;
            }
        }
        deliverCameraFrame(packed);setCameraStatus(tr("Live"));
    });
}
void PixDevice::startSurfaceCamera(){
    QCameraPermission perm;
    if(qApp->checkPermission(perm)==Qt::PermissionStatus::Undetermined){
        qApp->requestPermission(perm,this,[this](const QPermission&){updateCamera();});return;
    }
    if(qApp->checkPermission(perm)!=Qt::PermissionStatus::Granted){
        setCameraStatus(tr("Allow camera access in Android settings"));return;
    }
    if(selected<0||selected>=devices.size())return;
    camera=std::make_unique<QCamera>(devices.at(selected));
    session.setCamera(camera.get());session.setVideoSink(&surface);
    connect(camera.get(),&QCamera::errorOccurred,this,[this](auto,const QString &s){setCameraStatus(s);});
    camera->start();
}
void PixDevice::closeCamera(){
    if(camera){camera->stop();session.setCamera(nullptr);session.setVideoSink(nullptr);camera.reset();}
    lastCameraFrame.clear();
}
