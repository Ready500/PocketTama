#include "worker.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDebug>
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QTemporaryDir root;
    if(!root.isValid() || argc!=2 || !QFile::copy(argv[1],root.filePath("rom.bin")))return 1;
    Worker w;
    QString msg;
    QObject::connect(&w,&Worker::message,[&](QString text){msg=text;qInfo()<<text;});
    w.open(root.path(),"idl",true,true);
    const auto path=root.filePath("export.tamasave");
    w.exportTo(path);
    if(msg!="Save exported.")return 2;
    w.importFrom(path);
    if(msg!="Save imported.")return 3;
    QFile bad(path);
    if(!bad.open(QIODevice::ReadWrite)||!bad.resize(33))return 4;
    bad.close();
    w.importFrom(path);
    if(!msg.contains("incompatible"))return 5;
    w.exportTo(root.filePath("post.tamasave"));
    return msg=="Save exported."?0:6;
}
