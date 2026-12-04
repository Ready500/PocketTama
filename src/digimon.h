#pragma once
#include "audiosmoothing.h"

#include <QImage>
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <memory>

class QTemporaryDir;
class QAudioOutput;

class Digimon : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList models READ models CONSTANT)
    Q_PROPERTY(QVariantList classicTamaModels READ classicTamaModels CONSTANT)
    Q_PROPERTY(bool canSetAgeSpeed READ usesEpsonCore NOTIFY changed)
    Q_PROPERTY(bool classicTama READ isClassicTama NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)
    Q_PROPERTY(bool stopping READ stopping NOTIFY changed)
    Q_PROPERTY(bool canKeepDisplayOn MEMBER canKeepDisplayOn NOTIFY changed)
    Q_PROPERTY(bool monochrome READ monochrome NOTIFY changed)
    Q_PROPERTY(bool connection READ isConnection NOTIFY changed)
    Q_PROPERTY(QString title MEMBER title NOTIFY changed)
    Q_PROPERTY(QString modelId MEMBER id NOTIFY changed)
    Q_PROPERTY(QString notice MEMBER notice NOTIFY changed)
    Q_PROPERTY(int catchUpSeconds MEMBER catchUpSeconds NOTIFY changed)
    Q_PROPERTY(int frame MEMBER frame NOTIFY frameChanged)
    Q_PROPERTY(int volume READ volume NOTIFY volumeChanged)
public:
    explicit Digimon(const QString &root);
    ~Digimon() override;
    QVariantList models() const;
    QVariantList classicTamaModels() const;
    bool isClassicTama() const;
    bool busy() const { return phase != Idle; }
    bool running() const { return phase == Playing; }
    bool stopping() const { return phase == Stopping; }
    bool isConnection() const { return id == QStringLiteral("connectionv3"); }
    bool monochrome() const { return !isConnection() && !id.isEmpty() && id != QStringLiteral("digicolr"); }
    void setApplicationRunning(bool running);
    QImage image() const;
    QImage classicSymbols() const { return symbols; }
    int volume() const { return soundLevel; }
    Q_INVOKABLE void start(const QString &id, const QString &file = QString());
    Q_INVOKABLE bool hasFirmware(const QString &id) const;
    Q_INVOKABLE void buttons(int mask);
    Q_INVOKABLE void setAgeSpeed(int multiplier);
    Q_INVOKABLE void setVolume(int percent);
    Q_INVOKABLE void setEnglish(bool enabled) { english = enabled; }
    Q_INVOKABLE void setLcdColor(int choice);
    Q_INVOKABLE void setLcdShadow(bool enabled);
    Q_INVOKABLE void setAudioSmoothing(bool enabled);
    Q_INVOKABLE void setKeepDisplayOn(bool enabled);
    Q_INVOKABLE void testSound();
    Q_INVOKABLE void savePreview() const;
    Q_INVOKABLE void save();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE bool resetState(const QString &id);
    Q_INVOKABLE bool erase(const QString &id);
    Q_INVOKABLE void stop();

signals:
    void changed();
    void frameChanged();
    void volumeChanged();
    void started();

private:
    enum Phase { Idle, Checking, Booting, Playing, Stopping };
    void fail(const QString &message);
    void launch(bool allowSleepReplay = true);
    void receive();
    void beep(const QByteArray &arguments);
    void playClassicAudio(const QByteArray &packet);
    void queueAudio(const QByteArray &mono, int maximumMs = 40);
    void pumpAudio();
    void renderColorAudio();
    void prepareAudio();
    bool isClassicDigimon() const;
    bool usesEpsonCore() const { return isClassicTama() || isClassicDigimon(); }
    void startP1(const QString &file);
    void advanceP1();
    void paintP1();
    void saveP1();
    void startConnection(const QString &file);
    void advanceConnection();
    void paintConnection();
    void saveConnection();
    QImage classicDisplay() const;
    bool prepareClassicSegments(const QByteArray &svg);
    void prepareClassicSymbols(const QByteArray &svg);
    bool drawClassicSegments(const QByteArray &bits);
    QByteArray tonePcm(double frequency, int samples) const;
    void sendInput();
    QString romPath(const QString &id) const;
    QString root, engine, id, title, notice, checkingPath;
    std::unique_ptr<QTemporaryDir> incoming;
    std::unique_ptr<QAudioOutput> audio;
    QProcess process;
    QTimer watchdog;
    QTimer inputRetry;
    Phase phase = Idle;
    bool applicationRunning = true;
    bool paused = false;
    QString suspendedDevice;
    QByteArray pending;
    QTimer audioPump;
    QTimer connectionTimer;
    QTimer connectionPaintTimer;
    QElapsedTimer connectionClock;
    QByteArray connectionRom;
    QByteArray p1RomId, p1Frame;
    QVector<int> p1LcdIndexes;
    int p1TickFraction = 0;
    bool p1SaveValid = true;
    int connectionAudioRemainder = 0;
    double connectionPhase = 0;
    double connectionAmplitude = 0;
    double connectionToneHz = 0;
    qint64 connectionTimeMs = 0;
    qint64 connectionDebtMs = 0;
    int catchUpSeconds = 0;
    bool retrySleepReplay = false;
    bool connectionSaveValid = true;
    bool lcdShadow = true;
    bool english = true;
    int lcdColor = 0;
    QByteArray audioPcm;
    AudioSmoothing audioFilter;
    bool audioSmoothing = false;
    QElapsedTimer colorAudioClock;
    qint64 colorAudioSamples = 0;
    double colorAudioFrequency = 0, colorAudioPhase = 0, colorAudioGain = 0;
    bool colorAudioTone = false;
    QIODevice *audioSink = nullptr;
    int audioRate = 44100;
    int audioChannels = 1;
    bool testToneQueued = false;
    char inputState = '0';
    bool keepDisplayOn = false, canKeepDisplayOn = false;
    QImage lcd, symbols, classicLcd;
    struct ClassicSegment { QPoint origin; QImage mask; int common; int segment; };
    QVector<ClassicSegment> classicSegments;
    int frame = 0;
    int soundLevel = 70;
    unsigned ageSpeed = 1;
};
