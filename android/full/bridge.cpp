// SPDX-License-Identifier: GPL-3.0-or-later
#include "bridge.h"
#include <QJniObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QEventLoop>
#include <QTimer>
#include <QMutex>
#include <sys/socket.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

void PixPipe::start(QString,QStringList args){
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair)<0){
        reason=QString::fromLocal8Bit(strerror(errno));emit errorOccurred(QProcess::FailedToStart);return;
    }
    sock=pair[0];++id;active=true;closing=false;pending.clear();
    fcntl(sock,F_SETFL,fcntl(sock,F_GETFL)|O_NONBLOCK);
    reader=new QSocketNotifier(sock,QSocketNotifier::Read,this);
    writer=new QSocketNotifier(sock,QSocketNotifier::Write,this);
    writer->setEnabled(false);
    connect(reader,&QSocketNotifier::activated,this,[this]{emit readyReadStandardOutput();});
    connect(writer,&QSocketNotifier::activated,this,[this]{write({});});
    const auto json=QJsonDocument(QJsonArray::fromStringList(args.mid(2))).toJson(QJsonDocument::Compact);
    auto value=QJniObject::fromString(QString::fromUtf8(json));
    if(!QJniObject::callStaticMethod<jboolean>("org/ready500/pockettama/Host","launch","(ILjava/lang/String;)Z",jint(pair[1]),value.object<jstring>())){
        ::close(pair[1]);reason="Android Pix worker unavailable";emit errorOccurred(QProcess::FailedToStart);
        finish();return;
    }
    emit stateChanged();emit started();
}
void PixPipe::write(QByteArray data){
    if(!active)return;
    pending.append(data);
    while(!pending.isEmpty()){
        auto n=::send(sock,pending.constData(),pending.size(),MSG_NOSIGNAL);
        if(n<0 && errno==EINTR)continue;
        if(n<0 && errno==EAGAIN){writer->setEnabled(true);return;}
        if(n<=0){writer->setEnabled(false);return;}
        pending.remove(0,n);
    }
    writer->setEnabled(false);
    if(closing)shutdown(sock,SHUT_WR);
}
void PixPipe::closeWriteChannel(){closing=true;write({});}
QByteArray PixPipe::readAllStandardOutput(){
    QByteArray result;char block[65536];
    while(active && result.size()<1048576){
        auto n=recv(sock,block,sizeof block,0);
        if(n>0){result.append(block,n);continue;}
        if(n<0 && errno==EINTR)continue;
        if(n<0 && errno==EAGAIN)break;
        reader->setEnabled(false);QTimer::singleShot(0,this,[this,g=id]{if(g==id)finish();});break;
    }
    return result;
}
void PixPipe::finish(){
    if(!active)return;
    active=false;
    for(auto p:{reader,writer}){p->setEnabled(false);p->deleteLater();}
    ::close(sock);sock=-1;
    emit stateChanged();emit finished(closing?0:3,QProcess::NormalExit);
}
bool PixPipe::waitForFinished(int ms){
    if(!active)return true;
    QEventLoop loop;
    connect(this,&PixPipe::finished,&loop,&QEventLoop::quit);
    QTimer::singleShot(ms,&loop,&QEventLoop::quit);
    loop.exec();return !active;
}
PixPipe::~PixPipe(){if(sock>=0)::close(sock);}

static constexpr auto hostClass="org/ready500/pockettama/Host";
static QMutex screenMutex;
static Mobile *screenTarget=nullptr;
Mobile::Mobile(){QMutexLocker lock(&screenMutex); screenTarget=this;}
Mobile::~Mobile(){QMutexLocker lock(&screenMutex); screenTarget=nullptr;}
extern "C" JNIEXPORT void JNICALL Java_org_ready500_pockettama_Host_displayChanged(JNIEnv*,jclass){
    QMutexLocker lock(&screenMutex);
    if(screenTarget) QMetaObject::invokeMethod(screenTarget,"screenChanged",Qt::QueuedConnection);
}
bool Mobile::interactive(){
    return QJniObject::callStaticMethod<jboolean>(hostClass,"interactive","()Z");
}
void Mobile::minimize(){
    QJniObject::callStaticMethod<void>(hostClass,"minimize","()V");
}
void Mobile::pick(QString purpose){
    QJniObject::callStaticMethod<void>(hostClass,"pick","(Ljava/lang/String;)V",QJniObject::fromString(purpose).object<jstring>());
}
QString Mobile::take(){
    return QJniObject::callStaticObjectMethod(hostClass,"take","()Ljava/lang/String;").toString();
}
void Mobile::options(int mode,bool keep,bool notify){
    QJniObject::callStaticMethod<void>(hostClass,"options","(IZZ)V",jint(mode),jboolean(keep),jboolean(notify));
}
void Mobile::alert(QString name,QString message){
    QJniObject::callStaticMethod<void>(hostClass,"notifyPet","(Ljava/lang/String;Ljava/lang/String;)V",
          QJniObject::fromString(name).object<jstring>(),QJniObject::fromString(message).object<jstring>());
}
