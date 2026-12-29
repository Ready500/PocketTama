#pragma once
#include <QObject>
#include <QProcess>
#include <QSocketNotifier>
class PixPipe:public QObject {
 Q_OBJECT
public:
 using ExitStatus=QProcess::ExitStatus;
 using ProcessError=QProcess::ProcessError;
 static constexpr auto CrashExit=QProcess::CrashExit;
 static constexpr auto Running=QProcess::Running;
 static constexpr auto NotRunning=QProcess::NotRunning;
 QProcess::ProcessState state() const {return active?Running:NotRunning;}
 qint64 processId()const{return id;}
 QByteArray readAllStandardError(){return reason.toUtf8();}
 QByteArray readAllStandardOutput();
 QString errorString()const{return reason;}
 qint64 bytesToWrite()const{return pending.size();}
 void start(QString,QStringList);
 void write(QByteArray);
 void closeWriteChannel();
 bool waitForFinished(int);
 void kill(){closeWriteChannel();}
 ~PixPipe();
signals:
 void readyReadStandardOutput();
 void started();
 void readyReadStandardError();
 void stateChanged();
 void errorOccurred(ProcessError);
 void finished(int,ExitStatus);
private:
 bool active=false,closing=false;
 int sock=-1,id=0;
 QSocketNotifier *reader=nullptr,*writer=nullptr;
 QByteArray pending;
 QString reason;
 void finish();
};

class Mobile : public QObject {
    Q_OBJECT
public:
    Mobile();
    ~Mobile() override;
    Q_INVOKABLE void minimize();
    Q_INVOKABLE bool interactive();
    Q_SIGNAL void screenChanged();
    Q_INVOKABLE void pick(QString purpose);
    Q_INVOKABLE QString take();
    Q_INVOKABLE void options(int mode,bool keep,bool notify);
    Q_INVOKABLE void alert(QString name,QString message);
};
