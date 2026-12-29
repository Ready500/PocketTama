#pragma once

#include "pixcamera.h"
#include <QAudioOutput>
#include <QMap>
#include <QQueue>
#include <QElapsedTimer>
#include <QPointer>
#include <QCamera>
#include <QCameraInfo>
#include <QImage>
#include <QProcess>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <memory>

class PixDevice : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int clockMode READ clockMode WRITE setClockMode NOTIFY changed)
    Q_PROPERTY(bool parked READ parked NOTIFY changed)
    Q_PROPERTY(bool paused READ isPaused NOTIFY changed)
    Q_PROPERTY(bool timingEnabled READ timingEnabled WRITE setTimingEnabled NOTIFY timingEnabledChanged)
    Q_PROPERTY(QString timingText MEMBER timingText NOTIFY timingTextChanged)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool alarmWaiting MEMBER alarmWaiting NOTIFY changed)
    Q_PROPERTY(int catchUpSeconds MEMBER catchUpSeconds NOTIFY changed)
    Q_PROPERTY(double catchUpSpeed MEMBER catchUpSpeed NOTIFY changed)
    Q_PROPERTY(QString firmware READ firmware NOTIFY changed)
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString libraryKey READ libraryKey NOTIFY changed)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(int frame READ frameNumber NOTIFY frameChanged)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY changed)
    Q_PROPERTY(int cameraIndex READ cameraIndex NOTIFY changed)
    Q_PROPERTY(int previewToken MEMBER previewToken NOTIFY previewChanged)
    Q_PROPERTY(QString previewDevice READ previewDevice NOTIFY previewChanged)
    Q_PROPERTY(QString cameraStatus MEMBER cameraStatus NOTIFY cameraStatusChanged)
public:
    explicit PixDevice(const QString &root);
    ~PixDevice() override;
    bool running() const { return process.state() != QProcess::NotRunning; }
    int clockMode() const { return timeMode; }
    void setClockMode(int mode);
    bool parked() const { return parkedAt != 0; }
    bool isPaused() const { return paused; }
    bool timingEnabled() const { return monitor; }
    void setTimingEnabled(bool enabled);
    int speedMultiplier() const { return speed; }
    QString firmware() const { return libraryFirmware; }
    QString model() const;
    QString libraryKey() const { return "pix/" + librarySlot; }
    QVariantList profiles() const;
    Q_INVOKABLE bool changeProfile(const QString &slot, bool erase);
    int frameNumber() const { return frame; }
    QImage image() const { return display; }
    QString status() const { return message; }
    QVariantList cameras() const;
    int cameraIndex() const { return selected; }
    void setAlarmWake(bool enabled);
    void setDeviceSync(bool enabled);
    Q_INVOKABLE void checkAlarm() { send('J', QByteArray()); }
    void setSpeedFix(bool enabled);
    void setMirrorSelfieCamera(bool enabled) { mirrorSelfieCamera = enabled; }
    void setActive(bool on);
    void setVolume(int percent);
    Q_INVOKABLE void attachDisplay(QObject *item) { lcdItem = item; }
    Q_INVOKABLE bool start(const QString &firmware);
    Q_INVOKABLE void park();
    Q_INVOKABLE bool resumeSession(const QString &firmware);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void save();
    Q_INVOKABLE void hardwareReset();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE QUrl preview() const;
    Q_INVOKABLE void savePreview() const;
    Q_INVOKABLE bool changeLibraryEntry(bool erase);
    Q_INVOKABLE void selectCamera(int index);
    QString previewDevice() const;
    Q_INVOKABLE void previewFrame(int token, const QImage &image);
    Q_INVOKABLE void previewFailed(int token, const QString &reason);
    Q_INVOKABLE void setButtons(int mask);
    Q_INVOKABLE void setKeepDisplayOn(bool enabled);
    Q_INVOKABLE void setSpeed(int multiplier);
    Q_INVOKABLE void tap(int button);
    Q_INVOKABLE void swipe(int direction);

signals:
    void careCall(int hungerSeconds, int happinessSeconds);
    void timingEnabledChanged();
    void timingTextChanged();
    void previewChanged();
    void cameraStatusChanged();
    void changed();
    void frameChanged();
    void sessionReady();

private:
    void resetTiming();
    void sampleTiming(const uchar *data);
    bool monitor = false;
    QString timingText;
    QElapsedTimer hostClock;
    QElapsedTimer replayClock;
    int replayStart = 0;
    double catchUpSpeed = 0;
    qint64 boardStart = 0, cpuStart = 0, irqStart = 0, realStart = 0;
    qint64 audioStart = -1, pcmBytes = 0, lcdFrames = 0, syncedFrames = 0;
    void sendElapsed();
    QString timeKey;
    int timeMode = 1;
    qint64 clockGap(qint64 now, qint64 saved) const;
    qint64 parkedAt = 0;
    bool startSession(const QString &firmware, bool recovering);
    void readOutput();
    void pumpMedia();
    void resetMedia();
    void showFrame(const QByteArray &pixels);
    void updateFlow();
    struct Media { qint64 tick; QByteArray bytes; };
    qint64 previousHost = 0, previousFrames = 0, previousSync = 0, previousReal = 0;
    qint64 lastCpu = 0;
    int underruns = 0;
    bool audioPrimed = false;
    QQueue<Media> media;
    QTimer mediaTimer;
    QElapsedTimer mediaClock;
    qint64 mediaBase = 0, lastMediaTick = -1;
    bool throttled = false, awaitingSync = false;
    QPointer<QObject> lcdItem;
    QMetaObject::Connection syncConnection;
    quint64 syncId = 0;
    void updateCamera();
    void startSurfaceCamera();
#ifdef TAMA_SAILFISH
    void startNativeCamera(bool retry = true);
    QProcess *nativeCamera = nullptr;
    QByteArray nativeFrames;
#endif
    void setCameraStatus(const QString &text);
    void deliverCameraFrame(const QByteArray &pixels);
    void closeCamera();
    void openAudio();
    void closeAudio();
    void queueAudio(const QByteArray &pcm);
    void pumpAudio();
    void report(const QString &text);
    void send(char kind, const QByteArray &data = {});

    QProcess process;
    QTimer audioPump;
    std::unique_ptr<QAudioOutput> audio;
    QIODevice *audioSink = nullptr;
    PixCameraSurface surface;
    int previewToken = 0;
    QString cameraStatus;
    std::unique_ptr<QCamera> camera;
    QList<QCameraInfo> devices;
    QString savePath(const QString &firmware) const;
    QString root, message, libraryFirmware, sessionFirmware;
    QString librarySlot = "default", sessionSlot = "default";
    QMap<QString, QString> pixProfiles;
    bool sessionStarted = false, paused = false;
    bool recoveringSession = false, recoveryAvailable = true;
    QByteArray input, lastCameraFrame;
    QByteArray audioQueue;
    QImage display;
    int frame = 0, selected = -1, catchUpSeconds = 0;
    int volume = 70, audioRate = 24000, audioChannels = 1, audioPhase = 0;
    bool audioAttempted = false;
    bool alarmWake = false;
    bool alarmWaiting = false, deviceSync = false;
    qint64 backgroundSince = 0;
    void updateBackground();
    bool speedFix = true;
    bool mirrorSelfieCamera = true;
    int speed = 1;
    bool foreground = true, capture = false, stopping = false;
    bool keepDisplayOn = false;
};
