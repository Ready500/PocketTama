#pragma once
#include "audiosmoothing.h"
#include <QAudioOutput>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <memory>
extern "C" {
#include "session.h"
}

class Worker : public QObject
{
    Q_OBJECT
public:
    explicit Worker(QObject *parent = nullptr);
    ~Worker() override;
    void open(const QString &directory, const QString &model, bool fresh, bool compensate);
    void save(bool report = false);
    void hardwareReset();
    void setActive(bool active);
    void setDisplayOn(bool on);
    void setAgeSpeed(int multiplier);
    void setOptions(bool background, bool catchUp, bool autosave, int volume, bool smoothing, bool keepDisplay = false);
    void setPaused(bool paused);
    void setButtons(int mask);
    void exportTo(const QString &path);
    void importFrom(const QString &path);
    void installDlc(const QString &path);
    void shutdown();

signals:
    void frameReady(const QImage &frame);
    void message(const QString &text);
    void openFailed();
    void sessionChanged(bool loaded, const QString &model, bool canKeepDisplayOn);
    void catchUpChanged(int seconds);
    void careCall();

private:
    void advance();
    void accumulateTime(qint64 now);
    void updateTimer();
    bool foreground() const { return active && displayOn; }
    void paint();
    void resetAudio(bool start);
    void renderAudio();
    void checkCareCall();
    bool restore(TamaSession &target, const QByteArray &bytes, double &debt);
    QByteArray stateBytes(const TamaSession &source, double debt) const;
    bool activateImported(std::unique_ptr<TamaSession> candidate, const QByteArray &bytes, double debt);
    void resetClock();

    std::unique_ptr<TamaSession> session;
    QString folder;
    QByteArray romId;
    QTimer *timer;
    QTimer *audioTimer;
    QElapsedTimer time;
    qint64 previous = 0, lastSave = 0, lastPaint = 0;
    double pending = 0;
    int ageSpeed = 1;
    double offlinePending = 0;
    int shownDebt = -1;
    int buttons = 0, volume = 0;
    int wakeFrames = 0;
    bool displayOn = true, active = false, paused = false, background = true, catchUp = true, autosave = true;
    bool writesBlocked = false, audioUnavailable = false;
    bool audioSmoothing = false;
    bool keepDisplayOn = false, canKeepDisplayOn = false;
    AudioSmoothing audioFilter;
    QByteArray queuedAudio;
    QImage lastFrame;
    std::unique_ptr<QAudioOutput> audio;
    QIODevice *sink = nullptr;
    uint64_t audioCycle = 0;
    unsigned eventIndex = 0, careIndex = 0;
    double firstCareTone = -1, lastCareCall = -10;
    double phase = 0, fraction = 0, frequency = 0;
    bool tone = false;
};






