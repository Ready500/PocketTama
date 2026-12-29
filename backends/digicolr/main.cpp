#include "lcdprotocol.h"
#include "gpce4.h"
#include "buttoninput.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLockFile>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>
#ifdef Q_OS_WIN
#include <QApplication>
#include <QOpenGLWidget>
#include <QSurfaceFormat>
#include <QVBoxLayout>
#include <QWidget>
#include <windows.h>
#include <mmsystem.h>
#ifndef DIGICOLR_NATIVE_ONLY
#include <cmath>
#endif
#else
#include <QQuickPaintedItem>
#include <QQuickWindow>
#endif
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <limits>
#include <memory>
#include <utility>

namespace {
using namespace DigimonLcd;

void paintDisplay(QPainter &painter, const QRectF &bounds, qreal ratio, const QImage &frame)
{
    painter.fillRect(bounds, Qt::black);
    if (frame.isNull()) return;
    const qreal limit = std::min(bounds.width(), bounds.height()) * ratio / Side;
    const qreal factor = limit >= 1 ? int(limit) : limit;
    const qreal size = Side * factor / ratio;
    const qreal x = int((bounds.width() - size) * ratio / 2) / ratio;
    const qreal y = int((bounds.height() - size) * ratio / 2) / ratio;
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QRectF(x, y, size, size), frame);
}

#ifdef Q_OS_WIN
using ViewerApplication = QApplication;
using DisplayBase = QWidget;

class NativeAudio
{
public:
    NativeAudio()
    {
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 1;
        format.nSamplesPerSec = Gpce4::AudioRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 2;
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        if (waveOutOpen(&output, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            output = nullptr;
            std::fprintf(stderr, "Could not open the Windows audio output.\n");
        } else if (waveOutPause(output) == MMSYSERR_NOERROR) {
            framesToPrime = 2;
        }
    }

    ~NativeAudio()
    {
        if (!output) return;
        waveOutReset(output);
        for (auto &buffer : buffers)
            if (buffer.header.dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(output, &buffer.header, sizeof(WAVEHDR));
        waveOutClose(output);
    }

    void submit(const Gpce4::AudioFrame &samples)
    {
        if (!output) return;
        for (auto &buffer : buffers) {
            if (buffer.header.dwFlags & WHDR_INQUEUE) continue;
            buffer.samples = samples;
            auto &header = buffer.header;
            if (!(header.dwFlags & WHDR_PREPARED)) {
                header.lpData = reinterpret_cast<char *>(buffer.samples.data());
                header.dwBufferLength = sizeof(buffer.samples);
                if (waveOutPrepareHeader(output, &header, sizeof(header)) != MMSYSERR_NOERROR)
                    return;
            }
            if (waveOutWrite(output, &header, sizeof(header)) != MMSYSERR_NOERROR) {
                std::fprintf(stderr, "Could not queue Windows audio.\n");
            } else if (framesToPrime && --framesToPrime == 0) {
                waveOutRestart(output);
            }
            return;
        }
    }

private:
    struct Buffer {
        WAVEHDR header{};
        Gpce4::AudioFrame samples{};
    };
    HWAVEOUT output = nullptr;
    unsigned framesToPrime = 0;
    std::array<Buffer, 6> buffers{};
};

#ifndef DIGICOLR_NATIVE_ONLY
class Buzzer
{
public:
    ~Buzzer()
    {
        if (!wave.isEmpty()) PlaySoundW(nullptr, nullptr, 0);
    }

    bool play(int reload, int microseconds)
    {
        constexpr int SampleRate = 48000;
        constexpr int RampSamples = SampleRate / 1000;
        constexpr double TimerClock = 24000000.0; // Estimated clock for this firmware's PWM0 mode.
        constexpr double TwoPi = 6.283185307179586;
        const double frequency = TimerClock / (65536 - reload);
        if (frequency >= SampleRate / 2) return false;
        const int samples = int(qint64(microseconds) * SampleRate / 1000000);
        if (samples <= 0) return false;

        if (!wave.isEmpty()) PlaySoundW(nullptr, nullptr, 0);
        wave.clear();
        QDataStream out(&wave, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + samples * 2);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << quint32(SampleRate)
            << quint32(SampleRate * 2) << quint16(2) << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(samples * 2);
        for (int i = 0; i < samples; ++i) {
            const int ramp = std::min({i, samples - 1 - i, RampSamples});
            out << qint16(5000 * std::sin(TwoPi * frequency * i / SampleRate) * ramp / RampSamples);
        }
        return PlaySoundW(reinterpret_cast<LPCWSTR>(wave.constData()), nullptr,
                          SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }

private:
    QByteArray wave;
};
#endif


class VsyncDisplay final : public QOpenGLWidget
{
public:
    explicit VsyncDisplay(QWidget *parent) : QOpenGLWidget(parent)
    {
        QSurfaceFormat format;
        format.setSwapInterval(1);
        format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
        setFormat(format);
        setFocusPolicy(Qt::NoFocus);
    }

    QImage frame;

protected:
    void paintGL() override
    {
        QPainter painter(this);
        paintDisplay(painter, rect(), devicePixelRatioF(), frame);
    }
};

class Display : public DisplayBase
{
public:
    VsyncDisplay *enableVsync()
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        vsync = new VsyncDisplay(this);
        layout->addWidget(vsync);
        return vsync;
    }

    void disableVsync()
    {
        delete vsync;
        vsync = nullptr;
        update();
    }

    void setFrame(const QImage &image)
    {
        frame = image;
        if (vsync) {
            vsync->frame = image;
            vsync->update();
        } else {
            update();
        }
    }

    bool verifyPaintedFrame(const QImage &expected)
    {
        const QSize originalSize = size();
        resize(Side, Side);
        QImage painted(Side, Side, QImage::Format_RGB32);
        render(&painted);
        resize(originalSize);
        return painted == expected;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        paintDisplay(painter, rect(), devicePixelRatioF(), frame);
    }

private:
    VsyncDisplay *vsync = nullptr;
    QImage frame;
};
#else
using ViewerApplication = QGuiApplication;
using DisplayBase = QQuickWindow;

class Display final : public QQuickPaintedItem
{
public:
    using QQuickPaintedItem::QQuickPaintedItem;

    void setFrame(const QImage &image)
    {
        frame = image;
        update();
    }

    void paint(QPainter *painter) override
    {
        paintDisplay(*painter, boundingRect(), window()->devicePixelRatio(), frame);
    }

private:
    QImage frame;
};
#endif

#ifdef Q_OS_WIN
class Window final : public Display
#else
class Window final : public DisplayBase
#endif
{
public:
    int buttonMask = 0;
    int ageSpeed = 1;
    bool ageControls = false;
    bool bufferButtons = false;
    bool suspendButtons = false;
    DigimonButtonInput nativeButtons;

protected:
    void focusOutEvent(QFocusEvent *event) override
    {
        buttonMask = 0;
        nativeButtons.clear();
        DisplayBase::focusOutEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override { updateButtons(event, true); }
    void keyReleaseEvent(QKeyEvent *event) override { updateButtons(event, false); }

private:
    void updateButtons(QKeyEvent *event, bool pressed)
    {
        if (ageControls && event->key() >= Qt::Key_F1 && event->key() <= Qt::Key_F5) {
            constexpr int speeds[] = {1, 2, 4, 10, 30};
            if (pressed && !event->isAutoRepeat()) ageSpeed = speeds[event->key() - Qt::Key_F1];
            event->accept();
            return;
        }
        if (event->key() < Qt::Key_1 || event->key() > Qt::Key_3) {
            event->ignore();
            return;
        }
        if (!event->isAutoRepeat() && !suspendButtons) {
            const int bit = 1 << (event->key() - Qt::Key_1);
            if (pressed) buttonMask |= bit;
            else buttonMask &= ~bit;
            if (bufferButtons) nativeButtons.setMask(uint8_t(buttonMask));
        }
        event->accept();
    }
};

std::vector<uint8_t> readRom(const QString &path, qint64 size)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() != size) return {};
    const QByteArray bytes = file.read(size);
    return {bytes.cbegin(), bytes.cend()};
}

class NativeSave
{
public:
    NativeSave(const QString &directory, const QByteArray &firmwareId, Gpce4 &core,
               qint64 now = QDateTime::currentMSecsSinceEpoch())
        : core(core), identity(firmwareId)
    {
        if (!QDir().mkpath(directory)) {
            std::fprintf(stderr, "Could not create the save directory.\n");
            return;
        }
        path = QDir(directory).filePath(QString::fromLatin1(firmwareId.toHex()) + ".sav");
        lock = std::make_unique<QLockFile>(path + ".lock");
        lock->setStaleLockTime(0);
        if (!lock->tryLock()) {
            std::fprintf(stderr, "Could not lock the save file. This session will not autosave.\n");
            return;
        }

        QFile file(path);
        if (file.exists() && !restore(file, now)) {
            std::fprintf(stderr, "Could not restore the save file. It will be preserved.\n");
            return;
        }
        writable = true;
    }

    qint64 offlineFrames() const { return pending; }

    void save(qint64 frame, qint64 remaining, qint64 now = QDateTime::currentMSecsSinceEpoch())
    {
        if (!writable || frame == savedFrame) return;
        const auto state = core.saveState();
        if (state.empty()) return;
        QByteArray payload;
        QDataStream metadata(&payload, QIODevice::WriteOnly);
        metadata << now << remaining;
        payload.append(reinterpret_cast<const char *>(state.data()), int(state.size()));
        const auto checksum = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
        const auto header = QByteArray("DMC-GPCE4\2", 10) + identity;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(header) != header.size() ||
            file.write(checksum) != checksum.size() || file.write(payload) != payload.size() ||
            !file.commit()) {
            std::fprintf(stderr, "Could not write the save file.\n");
            return;
        }
        savedFrame = frame;
    }

private:
    bool restore(QFile &file, qint64 now)
    {
        constexpr int checksumSize = 32;
        constexpr int maxSaveSize = 256 * 1024;
        if (!file.open(QIODevice::ReadOnly) || file.size() > maxSaveSize)
            return false;
        const auto header = file.read(10);
        const bool legacy = header == QByteArray("DMC-GPCE4\1", 10);
        if ((!legacy && header != QByteArray("DMC-GPCE4\2", 10)) ||
            file.read(identity.size()) != identity)
            return false;
        const auto checksum = file.read(checksumSize);
        auto payload = file.readAll();
        if (checksum != QCryptographicHash::hash(payload, QCryptographicHash::Sha256))
            return false;
        qint64 remaining = 0;
        if (!legacy) {
            QDataStream metadata(payload);
            qint64 savedUtc = 0;
            metadata >> savedUtc >> remaining;
            const auto elapsed = savedUtc < now ? now - qMax<qint64>(0, savedUtc) : 0;
            if (metadata.status() != QDataStream::Ok || savedUtc <= 0 ||
                remaining < 0 || remaining > std::numeric_limits<qint64>::max() - elapsed)
                return false;
            remaining += elapsed / 1000 * 60 + (elapsed % 1000) * 60 / 1000;
            payload.remove(0, 2 * sizeof(qint64));
        }
        if (!core.loadState({payload.cbegin(), payload.cend()})) return false;
        pending = remaining;
        return true;
    }

    Gpce4 &core;
    QByteArray identity;
    QString path;
    std::unique_ptr<QLockFile> lock;
    qint64 savedFrame = 0;
    qint64 pending = 0;
    bool writable = false;
};

int runNative(ViewerApplication &app, const QStringList &args, int probeFrames,
              bool software = false, bool probeVsync = false)
{
    auto rom = readRom(args[0], 0x10000);
    auto flash = readRom(args[1], 0x800000);
    QCryptographicHash firmwareHash(QCryptographicHash::Sha256);
    firmwareHash.addData(reinterpret_cast<const char *>(rom.data()), int(rom.size()));
    firmwareHash.addData(reinterpret_cast<const char *>(flash.data()), int(flash.size()));
    auto core = std::make_unique<Gpce4>(std::move(rom), std::move(flash));
    if (!core->valid()) {
        std::fprintf(stderr, "Expected 64 KiB internal ROM and 8 MiB SPI flash.\n");
        return 2;
    }

    Window window;
    window.resize(480, 640);
    window.bufferButtons = true;
    int changes = 0;
    bool presented = false;
#ifdef Q_OS_WIN
    window.setWindowTitle("Digital Monster Color");
    window.setFocusPolicy(Qt::StrongFocus);
    Display &display = window;
    if ((!probeFrames && !software) || probeVsync) {
        auto *vsync = display.enableVsync();
        QObject::connect(vsync, &QOpenGLWidget::frameSwapped, &window, [&, vsync] {
            if (vsync->frame.isNull() || core->displayRevision() == 0) return;
            presented = true;
            if (probeVsync && changes >= probeFrames) app.exit(0);
        });
        QTimer::singleShot(1500, &window, [&, vsync] {
            if (vsync->isValid()) return;
            if (probeVsync) app.exit(1);
            else {
                display.disableVsync();
                std::fprintf(stderr, "OpenGL unavailable. Using software rendering.\n");
            }
        });
    }
    std::unique_ptr<NativeAudio> audio;
    if (!probeFrames) audio = std::make_unique<NativeAudio>();
#else
    Q_UNUSED(software)
    window.setTitle("Digital Monster Color");
    Display display(window.contentItem());
    auto resize = [&] { display.setSize(window.size()); };
    QObject::connect(&window, &QWindow::widthChanged, &display, resize);
    QObject::connect(&window, &QWindow::heightChanged, &display, resize);
    resize();
#endif

    uint64_t revision = std::numeric_limits<uint64_t>::max();
    QElapsedTimer clock;
    QTimer tick;
    QTimer autosave;
    qint64 frames = 0;
    qint64 remaining = 0;
    std::unique_ptr<NativeSave> save;
    if (!probeFrames) {
        save = std::make_unique<NativeSave>(app.applicationDirPath() + "/saves", firmwareHash.result(), *core);
        remaining = save->offlineFrames();
        window.suspendButtons = remaining > 0;
        window.ageControls = true;
        const auto saveNow = [&] { save->save(frames, remaining); };
        QObject::connect(&autosave, &QTimer::timeout, &window, saveNow);
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &window, saveNow);
        autosave.start(30000);
    }
    int lastSpeed = 1;
    qint64 lastTick = 0;
    qint64 credit = 0;
    QString previousTitle;
    constexpr qint64 FrameCredit = 1000000000;
    tick.setTimerType(Qt::PreciseTimer);
    QObject::connect(&tick, &QTimer::timeout, &window, [&] {
        const qint64 now = clock.nsecsElapsed();
        const qint64 elapsed = qMin(now - lastTick, FrameCredit / 4);
        lastTick = now;
        const bool catchingUp = remaining > 0;
        const int speed = window.ageSpeed;
        if (speed != lastSpeed || catchingUp) credit = 0;
        lastSpeed = speed;
        if (!catchingUp)
            credit = qMin(credit + elapsed * 60 * speed, 60 * FrameCredit);
        const int interval = catchingUp || speed > 1 ? 1 : 4;
        if (tick.interval() != interval) tick.setInterval(interval);

        if (window.ageControls) {
            const auto title = catchingUp
                ? QString("Digital Monster Color — Catching up: %1 s remaining")
                      .arg(remaining / 60 + (remaining % 60 != 0))
                : QString("Digital Monster Color — %1× (F1–F5)").arg(speed);
            if (title != previousTitle) {
#ifdef Q_OS_WIN
                window.setWindowTitle(title);
#else
                window.setTitle(title);
#endif
                previousTitle = title;
            }
        }

        bool advanced = false;
        while (catchingUp ? remaining > 0 : credit >= FrameCredit) {
            Gpce4::AudioFrame *sound = nullptr;
#ifdef Q_OS_WIN
            Gpce4::AudioFrame samples;
            if (audio && !catchingUp && speed == 1) sound = &samples;
#endif
            if (!core->advanceFrame(catchingUp ? 0 : window.nativeButtons.sample(), sound,
                                    catchingUp || speed > 1)) {
                std::fprintf(stderr, "CPU stopped at %06x on opcode %04x.\n",
                             unsigned(core->instructionAddress()), unsigned(core->opcode()));
                app.exit(1);
                return;
            }
#ifdef Q_OS_WIN
            if (sound) audio->submit(samples);
#endif
            ++frames;
            advanced = true;
            if (catchingUp) --remaining;
            else credit -= FrameCredit;
            // Return to the event loop so close and autosave work during replay.
            if (clock.nsecsElapsed() - now >= 8000000 || (!catchingUp && speed == 1)) break;
        }
        if (!remaining) window.suspendButtons = false;
        if (!advanced || revision == core->displayRevision()) return;
        revision = core->displayRevision();
        const auto &pixels = core->displayFrame();
        QImage image(Side, Side, QImage::Format_RGB32);
        for (int y = 0; y < Side; ++y) {
            auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < Side; ++x) {
                const auto pixel = pixels[y * Side + x];
                row[x] = qRgb((pixel >> 11) << 3, ((pixel >> 5) & 63) << 2, (pixel & 31) << 3);
            }
        }
        display.setFrame(image);
#ifdef Q_OS_WIN
        if (probeFrames && !probeVsync && !display.verifyPaintedFrame(image)) {
            app.exit(1);
            return;
        }
#endif
        ++changes;
        if (probeFrames && changes >= probeFrames && (!probeVsync || presented))
            app.exit(0);
    });
    if (probeFrames) QTimer::singleShot(10000, &app, [&] { app.exit(1); });
    if (!probeFrames || probeVsync) window.show();
    clock.start();
    tick.start(4);
    return app.exec();
}
}

int main(int argc, char **argv)
{
#ifdef Q_OS_WIN
    auto format = QSurfaceFormat::defaultFormat();
    format.setSwapInterval(1);
    format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(format);
#endif
    ViewerApplication app(argc, argv);
    QCoreApplication::setApplicationName("digicolr-viewer");
    QCommandLineParser parser;
    parser.setApplicationDescription("Digital Monster Color LCD and keypad test");
    parser.addHelpOption();
#ifdef DIGICOLR_NATIVE_ONLY
    parser.addPositionalArgument("internal-rom", "Raw 64 KiB internal ROM.", "[internal-rom]");
    parser.addPositionalArgument("spi-flash", "Raw 8 MiB SPI flash.", "[spi-flash]");
    const QCommandLineOption probe("probe", "Exit after the given number of distinct frames.", "frames");
    parser.addOption(probe);
#ifdef Q_OS_WIN
    const QCommandLineOption software("software", "Use the software renderer.");
    const QCommandLineOption probeVsync("probe-vsync", "Require an OpenGL buffer swap during --probe.");
    parser.addOption(software);
    parser.addOption(probeVsync);
#endif
    parser.process(app);
    auto args = parser.positionalArguments();
    const bool defaultPaths = args.isEmpty();
    if (defaultPaths) {
        const QString roms = app.applicationDirPath() + "/firmware/";
        args << roms + "internal_rom_221017a.bin" << roms + "dmc_v1_base.bin";
    }
    if (args.size() != 2) parser.showHelp(2);
    bool probeValid = false;
    const int probeFrames = parser.isSet(probe) ? parser.value(probe).toInt(&probeValid) : 0;
    if (parser.isSet(probe) && (!probeValid || probeFrames < 1)) return 2;
#ifdef Q_OS_WIN
    if (parser.isSet(probeVsync) && (!probeFrames || parser.isSet(software))) return 2;
    return runNative(app, args, probeFrames, parser.isSet(software), parser.isSet(probeVsync));
#else
    return runNative(app, args, probeFrames);
#endif
#else
    parser.addPositionalArgument("engine-or-rom", "MAME executable or raw internal ROM with --native.");
    parser.addPositionalArgument("rom-directory-or-flash", "ROM directory or raw SPI flash with --native.");
    const QCommandLineOption native("native", "Run the built-in GPCE4 core with two raw firmware files.");
    const QCommandLineOption probe("probe", "Exit after receiving the given number of distinct frames.", "frames");
    const QCommandLineOption timing("timing-report", "Print MAME's real-time speed and longest tick interval.");
    parser.addOption(probe);
    parser.addOption(native);
    parser.addOption(timing);
#ifdef Q_OS_WIN
    const QCommandLineOption probeAudio("probe-audio", "Press C and require a firmware buzzer pulse during --probe.");
    parser.addOption(probeAudio);
    const QCommandLineOption software("software", "Use the Windows software renderer.");
    const QCommandLineOption probeVsync("probe-vsync", "Require an OpenGL buffer swap during --probe.");
    parser.addOption(software);
    parser.addOption(probeVsync);
#endif
    parser.process(app);
    const auto args = parser.positionalArguments();
    if (args.size() != 2) parser.showHelp(2);
    bool probeValid = false;
    const int probeFrames = parser.isSet(probe) ? parser.value(probe).toInt(&probeValid) : 0;
    if (parser.isSet(probe) && (!probeValid || probeFrames < 1)) return 2;
    const bool timingReport = parser.isSet(timing);
    const int requiredTimingSamples = timingReport && probeFrames ? 2 : 0;
    int timingSamples = 0;

#ifdef Q_OS_WIN
    const bool testAudio = parser.isSet(probeAudio);
    const bool testVsync = parser.isSet(probeVsync);
    if (testVsync && (!probeFrames || parser.isSet(software))) return 2;
    if (testAudio && !probeFrames) return 2;
    Buzzer buzzer;
#else
    const bool testAudio = false;
    const bool testVsync = false;
#endif
    if (parser.isSet(native)) {
        if (timingReport || testAudio) return 2;
#ifdef Q_OS_WIN
        return runNative(app, args, probeFrames, parser.isSet(software), testVsync);
#else
        return runNative(app, args, probeFrames);
#endif
    }
    bool soundPlayed = false;
    bool vsyncPresented = false;
    int inputFrame = 0;

    QTemporaryDir runDir;
    const QString script = runDir.path() + "/host.lua";
    if (!runDir.isValid() || !QFile::copy(":/host.lua", script)) return 1;

    Window window;
#ifdef Q_OS_WIN
    window.setWindowTitle("Digital Monster Color");
    window.setFocusPolicy(Qt::StrongFocus);
    window.resize(480, 640);
    Display &display = window;
    if ((!probeFrames && !parser.isSet(software)) || testVsync) {
        auto *vsync = display.enableVsync();
        QObject::connect(vsync, &QOpenGLWidget::frameSwapped, &window, [&, vsync] {
            if (vsync->frame.isNull()) return;
            if (!vsyncPresented) std::fprintf(stderr, "Windows OpenGL renderer presented an LCD frame.\n");
            vsyncPresented = true;
        });
        QTimer::singleShot(1500, &window, [&, vsync] {
            if (!vsync->isValid()) {
                display.disableVsync();
                std::fprintf(stderr, "OpenGL initialization failed. Using software rendering.\n");
            }
        });
    }
#else
    window.setTitle("Digital Monster Color");
    window.resize(480, 640);
    Display display(window.contentItem());
    auto resize = [&] { display.setSize(window.size()); };
    QObject::connect(&window, &QWindow::widthChanged, &display, resize);
    QObject::connect(&window, &QWindow::heightChanged, &display, resize);
    resize();
#endif

    QProcess emulator;
    const QString program = QFileInfo(args.at(0)).absoluteFilePath();
    const QString roms = QDir(args.at(1)).absolutePath();
    emulator.setWorkingDirectory(runDir.path());
#ifdef Q_OS_WIN
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("DMC_ASYNC_INPUT", "1");
    emulator.setProcessEnvironment(environment);
    QByteArray publishedInput;
#endif
    auto sendInput = [&](const QByteArray &input) {
#ifdef Q_OS_WIN
        if (publishedInput == input) return true;
        QSaveFile state(runDir.filePath("buttons"));
        const QByteArray line = input + '\n';
        if (!state.open(QIODevice::WriteOnly) || state.write(line) != line.size() || !state.commit()) return false;
        publishedInput = input;
        return true;
#else
        return emulator.write(input + '\n') >= 0;
#endif
    };
    QObject::connect(&emulator, &QProcess::readyReadStandardError, &window, [&] {
        const auto errors = emulator.readAllStandardError();
        std::fwrite(errors.constData(), 1, errors.size(), stderr);
    });
    QByteArray pending;
    QImage image;
    int frameCount = 0;
    bool stopping = false;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    watchdog.setInterval(10000);
    auto protocolError = [&](const char *error) {
        std::fprintf(stderr, "%s\n", error);
        stopping = true;
        emulator.kill();
        app.exit(1);
    };
    QObject::connect(&watchdog, &QTimer::timeout, &window, [&] {
        if (!stopping) protocolError("MAME did not send an LCD message in time.");
    });
    QObject::connect(&emulator, &QProcess::readyReadStandardOutput, &window, [&] {
        pending += emulator.readAllStandardOutput();
        int newline = pending.indexOf('\n');
        while (newline >= 0) {
            const QByteArray line = pending.left(newline).trimmed();
            pending.remove(0, newline + 1);
            newline = pending.indexOf('\n');
            if (stopping) continue;
            if (line.startsWith(TimingPrefix)) {
                const auto fields = line.mid(TimingPrefix.size()).split(' ');
                bool emuValid = false, wallValid = false, gapValid = false;
                const auto emuUsec = fields.value(0).toLongLong(&emuValid);
                const auto wallUsec = fields.value(1).toLongLong(&wallValid);
                const auto gapUsec = fields.value(2).toLongLong(&gapValid);
                if (fields.size() != 3 || !emuValid || !wallValid || !gapValid ||
                    emuUsec <= 0 || wallUsec <= 0 || gapUsec <= 0 || gapUsec > wallUsec) {
                    protocolError("Invalid timing data from MAME.");
                    return;
                }
                ++timingSamples;
                const double speed = 100.0 * emuUsec / wallUsec;
                if (timingReport || (!probeFrames && (speed < 98.0 || speed > 102.0))) {
                    std::fprintf(stderr, "MAME timing: %.2f%% of real time, maximum tick gap %.2f ms.\n",
                                 speed, gapUsec / 1000.0);
                }
                continue;
            }
            if (line.startsWith("DMC BEEP ")) {
                const auto fields = line.mid(9).split(' ');
                bool reloadValid = false, durationValid = false;
                const int reload = fields.value(0).toInt(&reloadValid);
                const int duration = fields.value(1).toInt(&durationValid);
                if (fields.size() != 2 || !reloadValid || reload < 1 || reload > 65535 ||
                    !durationValid || duration < 1 || duration > 1000000) {
                    protocolError("Invalid PWM data from MAME.");
                    return;
                }
#ifdef Q_OS_WIN
                const bool played = buzzer.play(reload, duration);
                if (!played) std::fprintf(stderr, "Windows could not play the buzzer pulse.\n");
                if (testAudio && played) {
                    soundPlayed = true;
                    std::fprintf(stderr, "Played firmware buzzer pulse (%d us, reload %04x).\n", duration, reload);
                }
#endif
                continue;
            }
            if (line.startsWith(FramePrefix) || line.startsWith(RowsPrefix) || line == Black) {
                if (!updateLcd(line, image)) {
                    protocolError("Invalid LCD pixel data from MAME.");
                    return;
                }
                display.setFrame(image);
#ifdef Q_OS_WIN
                if (probeFrames && !testVsync && !display.verifyPaintedFrame(image)) {
                    protocolError("The Windows viewer did not paint the LCD frame correctly.");
                    return;
                }
#endif
                ++frameCount;
            } else if (line != Keep) {
                if (!line.startsWith("DMC ")) continue;
                protocolError("Unexpected LCD message from MAME.");
                return;
            }
            if (probeFrames && frameCount >= probeFrames && (!testAudio || soundPlayed) &&
                (!testVsync || vsyncPresented) && timingSamples >= requiredTimingSamples) {
                if (sendInput("quit")) stopping = true;
                continue;
            }
            watchdog.start();
            ++inputFrame;
            const int mask = testAudio ? (inputFrame >= 61 && inputFrame < 121 ? 4 : 0) : window.buttonMask;
            sendInput(QByteArray::number(mask));
        }
        if (pending.size() > FrameBytes * 2 + 64) {
            protocolError("MAME LCD message exceeded the size limit.");
        }
    });
    QObject::connect(&emulator, &QProcess::errorOccurred, &window, [&](QProcess::ProcessError) {
        std::fprintf(stderr, "%s\n", qPrintable(emulator.errorString()));
        if (!stopping) app.exit(1);
    });
    QObject::connect(&emulator, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
                     &window, [&](int code, QProcess::ExitStatus status) {
        std::fprintf(stderr, "MAME ended after %d distinct LCD frames.\n", frameCount);
        app.exit(status == QProcess::NormalExit && (!probeFrames || frameCount >= probeFrames) &&
                     (!testAudio || soundPlayed) && (!testVsync || vsyncPresented) &&
                     timingSamples >= requiredTimingSamples
                     ? code : 1);
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &window, [&] {
        stopping = true;
        if (emulator.state() == QProcess::NotRunning) return;
        sendInput("quit");
        if (emulator.waitForFinished(750)) return;
        emulator.kill();
        emulator.waitForFinished(750);
    });

    if (!probeFrames || testVsync) window.show();
    QStringList options{"digicolr", "-rompath", roms, "-noreadconfig", "-skip_gameinfo",
                        "-video", "none", "-sound", "none", "-noautoframeskip", "-frameskip", "0",
                        "-throttle", "-speed", "1.0", "-norefreshspeed",
                        "-autoboot_delay", "0",
                        "-autoboot_script", "host.lua"};
    if (probeFrames) {
        options << "-seconds_to_run" << (timingReport ? "13" : "10");
        if (!testVsync && !timingReport) options << "-nothrottle";
    }
#ifdef Q_OS_WIN
    // Keep MAME's real-time throttle but avoid Windows sleep overshoot during LCD transitions.
    options << "-nosleep";
    if (!sendInput("0")) {
        std::fprintf(stderr, "Could not create the MAME input state file.\n");
        return 1;
    }
#endif
    watchdog.start();
    emulator.start(program, options);
    return app.exec();
#endif
}





