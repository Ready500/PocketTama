# SPDX-License-Identifier: GPL-3.0-or-later
import re,sys,os
from pathlib import Path
src=Path('../..').resolve()
build=Path(sys.argv[1])
def put(path,text):
    target=build/path
    target.parent.mkdir(parents=True,exist_ok=True)
    data=text.encode() if isinstance(text,str) else text
    if not target.exists() or target.read_bytes()!=data:target.write_bytes(data)
def splice(text,a,b,new):
    start=text.index(a)
    return text[:start]+new+text[text.index(b,start):]
(build/'package').mkdir(parents=True,exist_ok=True)
for path in (src/'src').iterdir():
    if path.suffix not in ('.h','.cpp') or path.stem=='pixcamera': continue
    s=path.read_text(encoding='utf8')
    if path.name=='main.cpp':
        s=re.sub(r'application->setApplicationVersion\("0.2.0-rc[0-9]+"\);', 'application->setApplicationVersion("0.2.0-rc137-android5");', s)
    s=s.replace('QAudioOutput','QAudioSink').replace('#include <QAudioDeviceInfo>','#include <QMediaDevices>\n#include <QAudioDevice>\n#include <QAudioSink>').replace('QAudioDeviceInfo::defaultOutputDevice','QMediaDevices::defaultAudioOutput')
    s=re.sub(r'format\.set(SampleType|Codec|ByteOrder)\(.*?\);','',s).replace('format.setSampleSize(16);','format.setSampleFormat(QAudioFormat::Int16);')
    if path.stem=='pixdevice':
        s=s.replace('void PixDevice::updateCamera()\n{','''void PixDevice::updateCamera()
{
    if (devices.isEmpty() && capture && foreground && running() && !parked() && !paused) {
        QCameraPermission permission;
        if (qApp->checkPermission(permission)==Qt::PermissionStatus::Undetermined) {
            qApp->requestPermission(permission,this,[this](const QPermission&){updateCamera();});
            return;
        }
        if (qApp->checkPermission(permission)==Qt::PermissionStatus::Granted) {
            devices=QMediaDevices::videoInputs();
            if (!devices.isEmpty()) {
                selected=0;
                for(int i=0;i<devices.size();++i)
                    if(devices[i].position()==QCameraDevice::BackFace){selected=i;break;}
                emit changed();
            }
        }
    }''')
        s=s.replace('QProcess','PixPipe').replace('#include <PixPipe>','#include "bridge.h"').replace('#include "pixcamera.h"','#include <QMediaCaptureSession>\n#include <QVideoSink>\n#include <QPermissions>').replace('#include <QCameraInfo>','#include <QCameraDevice>')
        s=s.replace('QCameraInfo::availableCameras()', 'QMediaDevices::videoInputs()').replace('QCameraInfo','QCameraDevice').replace('QCamera::FrontFace','QCameraDevice::FrontFace').replace('QCamera::BackFace','QCameraDevice::BackFace')
        s=s.replace('PixCameraSurface surface;', 'QMediaCaptureSession session;\n    QVideoSink surface;\n    qint64 lastShot = 0;')
        if path.suffix=='.cpp':
            s=splice(s,'    connect(&surface,','\n}', '    connectCamera();')
            s=splice(s,'    if (!QFileInfo(script).isFile()', '    const QString folder','')
            s=splice(s,'QString PixDevice::previewDevice()', 'void PixDevice::setCameraStatus','QString PixDevice::previewDevice() const { return {}; }\n')
            s=splice(s,'void PixDevice::previewFrame(', 'void PixDevice::send(char','void PixDevice::previewFrame(int,const QImage&) {}\nvoid PixDevice::previewFailed(int,const QString&) {}\n')
            mirror=(src/'src/pixcamera.cpp').read_text()
            mirror=mirror[mirror.index('QByteArray PixCameraSurface::mirrorYuyv'):].split('\n}')[0]+'\n}\n'
            s=s.replace('void PixDevice::deliverCameraFrame','static '+mirror.replace('PixCameraSurface::','').replace('Width','320').replace('Height','240')+'\nvoid PixDevice::deliverCameraFrame').replace('PixCameraSurface::mirrorYuyv','mirrorYuyv')
        else:s=s.replace('void startSurfaceCamera();','void connectCamera();\n    void startSurfaceCamera();')
    s=s.replace('qBound<qint64>(0,','std::clamp<qint64>(0,').replace('device.deviceName()','device.description()')
    s=s.replace('audio->periodSize()', 'int(audio->format().bytesForDuration(10000))')
    if path.name=='pixdevice.cpp':
        s=s.replace('void PixDevice::updateBackground()\n{\n#ifdef TAMA_SAILFISH','void PixDevice::updateBackground()\n{\n#ifdef Q_OS_ANDROID')
    if path.name=='main.cpp':
        s=s.replace('#ifdef TAMA_SAILFISH\n        pix.setAlarmWake', '#ifdef Q_OS_ANDROID\n        pix.setAlarmWake')
    if path.name=='main.cpp':
        s=s.replace('    QQmlApplicationEngine desktop;', '    Mobile mobile;\n    QQmlApplicationEngine desktop;\n    desktop.rootContext()->setContextProperty("mobile",&mobile);')
        s=s.replace('    QLocale::setDefault','    qputenv("QT_BLOCK_EVENT_LOOPS_WHEN_SUSPENDED","0");\n    QLocale::setDefault')
    if path.name=='worker.cpp':
        s=s.replace('    if (bytes.isEmpty() || QFileInfo::exists(path)', '''    if(path.startsWith("content://")){
        QFile out(path);
        if(bytes.isEmpty() || !out.open(QIODevice::WriteOnly|QIODevice::Truncate) ||
           out.write(bytes)!=bytes.size() || !out.flush()){
            emit message(tr("Export failed. Keep your original save."));
            return;
        }
        out.close();
        QFile check(path);
        if(!check.open(QIODevice::ReadOnly))
            emit message(tr("Save written. Provider does not allow verification."));
        else if(check.read(bytes.size()+1)!=bytes || check.error()!=QFileDevice::NoError)
            emit message(tr("Export verification failed. Keep your original save."));
        else emit message(tr("Save exported and verified."));
        return;
    }
    if (bytes.isEmpty() || QFileInfo::exists(path)''')
    if path.name=='pixdevice.cpp':
        s=s.replace('    const auto save = savePath(sessionFirmware);','''    const auto save = savePath(sessionFirmware);
    const QString legacy=QFileInfo(sessionFirmware).absolutePath()+"/"+QFileInfo(sessionFirmware).completeBaseName()+".tamasave";
    if(!QFileInfo::exists(save) && QFileInfo::exists(legacy) && !QFileInfo::exists(save+".migrated")){
        for(auto suffix:QStringList{".flash",".rtc",""}){
            if(QFileInfo::exists(legacy+suffix) && !QFileInfo::exists(save+suffix) && !QFile::copy(legacy+suffix,save+suffix)){
                report(tr("Unable to migrate preview save"));return false;
            }
        }
        QFile marker(save+".migrated"); marker.open(QIODevice::WriteOnly);
    }''')
    put('src/'+path.name,s)
qrc=(src/'qml.qrc').read_text()
qrc=re.sub(r' *<file>qml/(Sailfish|Silica|PixHeartbeat).*','',qrc)
put('qml.qrc',qrc)
for name in re.findall(r'<file>(.*?)</file>',qrc):
    s=(src/name).read_text(encoding='utf8')
    if name.endswith('Emulator.qml'):
        s=s.replace('qsTr("Quit")','qsTr("Return to Home")').replace('if (quitToHome && deviceActive) resumeDevice()', 'if (deviceActive) resumeDevice()')
        choice=s[s.index('                        else if (purpose === "pix")'):s.index('                    }, f.directory ?')]
        s=splice(s,'    function browse(task)', '    function exporting()',Path('mobile.qml.inc').read_text()+choice+'    }\n')
        s=s.replace('if (nativeMenus)\n                rows.push(row(qsTr("Care Notifications")','if (true)\n                rows.push(row(qsTr("Care Notifications")').replace('if (nativeMenus && pix.cameras.length)','if (pix.cameras.length)').replace('if (nativeMenus) rows.push(row(qsTr("Camera status")','rows.push(row(qsTr("Camera status")')
        s=s.replace('Component.onCompleted: {','Component.onCompleted: {\n        view.refreshAndroid()',1)
        s=s.replace('go("files")','browse(purpose)').replace('if (quitToHome)\n                rows.push(row(qsTr("Keep Screen On")','if (true)\n                rows.push(row(qsTr("Keep Screen On")')
    if name.endswith('Desktop.qml'):
        s=Path('AndroidWindow.qml').read_text(encoding='utf-8-sig')
    if name.endswith('DesktopMenus.qml'):
        s=s.replace('columnsPerRow: 3','columnsPerRow: Math.max(2, Math.min(6, Math.floor(width / 136)))').replace('cellHeight: height / 3','cellHeight: Math.min(cellWidth + 72, Math.max(150, height / Math.max(1, Math.round(height / (cellWidth + 52)))))')
        s=s.replace('height: Math.max(50,','height: Math.max(60,')
    if name.endswith('PetButtons.qml'):
        s=s.replace('maxDiameter: 53','maxDiameter: 66').replace('availableWidth * 0.145','availableWidth * 0.16')
    if name.endswith('PixView.qml'):
        s=s.replace('Math.max(42, Math.min(53,','Math.max(48, Math.min(66,')
    put(name,s)

template=Path(os.environ['QT_ANDROID'])/'src/android/templates'
manifest=(template/'AndroidManifest.xml').read_text()
manifest=manifest.replace('org.qtproject.example','org.ready500.pockettama').replace('org.qtproject.qt.android.bindings.QtActivity','org.ready500.pockettama.Host').replace('android:screenOrientation="unspecified"','android:screenOrientation="portrait"')
manifest=manifest.replace('-- %%INSERT_VERSION_CODE%% --','13705').replace('-- %%INSERT_VERSION_NAME%% --','0.2.0-RC137-android5').replace('-- %%INSERT_APP_NAME%% --','PocketTama').replace('-- %%INSERT_APP_ICON%% --','@drawable/pockettama')
manifest=manifest.replace('<!-- %%INSERT_PERMISSIONS -->','\n'.join('<uses-permission android:name="android.permission.'+p+'"/>' for p in ['CAMERA','POST_NOTIFICATIONS','WAKE_LOCK','FOREGROUND_SERVICE','FOREGROUND_SERVICE_SPECIAL_USE'])+'\n<uses-feature android:name="android.hardware.camera.any" android:required="false"/>')
manifest=re.sub(r'android:allowBackup="[^"]*"','',manifest)
manifest=manifest.replace('android:requestLegacyExternalStorage="true"','android:allowBackup="false"').replace('</activity>','''<meta-data android:name="android.app.background_running" android:value="true"/>
        </activity>
        <receiver android:name="org.ready500.pockettama.Host$Pulse" android:exported="false"/>
        <service android:name="org.ready500.pockettama.Host$Keeper" android:foregroundServiceType="specialUse" android:exported="false">
         <property android:name="android.app.PROPERTY_SPECIAL_USE_FGS_SUBTYPE" android:value="User-selected virtual pet emulation and local care alarms"/>
        </service>''')
put('package/AndroidManifest.xml',manifest)
gradle=(template/'build.gradle').read_text()
gradle=gradle.replace("classpath 'com.android.tools.build:gradle:8.10.1'", "classpath 'com.android.tools.build:gradle:8.10.1'\n        classpath 'com.chaquo.python:gradle:17.0.0'")
gradle=gradle.replace('apply plugin: qtGradlePluginType',"""apply plugin: qtGradlePluginType
apply plugin: 'com.chaquo.python'
chaquopy {
    defaultConfig {
        version = '3.13'
        pyc { src = false }
    }
    sourceSets { main { srcDir 'python' } }
}""").replace('jniLibs.srcDirs = [\'libs\']',"jniLibs.srcDirs = ['libs','pixlib']").replace('    lintOptions {','    packaging { jniLibs.useLegacyPackaging = true }\n    lintOptions {')
put('package/build.gradle',gradle)
put('package/res/drawable-nodpi/pockettama.png',(src/'icons/PocketTama.png').read_bytes())
put('package/src/org/ready500/pockettama/Host.java',Path('Host.java').read_text())
put('package/python/android_album.py',Path('android_album.py').read_text())
put('package/python/pix_worker.py',Path('worker.py').read_text())
for path in Path('../generated/python').glob('*.py'):
    put('package/python/'+path.name,path.read_bytes())
put('package/pixlib/arm64-v8a/libpix.so',Path('../generated/libs/arm64-v8a/libpix.so').read_bytes())
