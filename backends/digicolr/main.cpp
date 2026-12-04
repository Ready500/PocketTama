#include "lcdprotocol.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>
#ifdef Q_OS_WIN
#include <QApplication>
#include <QDataStream>
#include <QOpenGLWidget>
#include <QSurfaceFormat>
#include <QVBoxLayout>
#include <QWidget>
#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#else
#include <QQuickPaintedItem>
#include <QQuickWindow>
#endif
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cstdio>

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

protected:
    void focusOutEvent(QFocusEvent *event) override
    {
        buttonMask = 0;
        DisplayBase::focusOutEvent(event);
    }

    void keyPressEvent(QKeyEvent *event) override { updateButtons(event, true); }
    void keyReleaseEvent(QKeyEvent *event) override { updateButtons(event, false); }

private:
    void updateButtons(QKeyEvent *event, bool pressed)
    {
        if (event->key() < Qt::Key_1 || event->key() > Qt::Key_3) {
            event->ignore();
            return;
        }
        if (!event->isAutoRepeat()) {
            const int bit = 1 << (event->key() - Qt::Key_1);
            if (pressed) buttonMask |= bit;
            else buttonMask &= ~bit;
        }
        event->accept();
    }
};
}

int main(int argc, char **argv)
{
    ViewerApplication app(argc, argv);
    QCoreApplication::setApplicationName("digicolr-viewer");
    QCommandLineParser parser;
    parser.setApplicationDescription("Digital Monster Color LCD and keypad test");
    parser.addHelpOption();
    parser.addPositionalArgument("mame", "Path to the native MAME executable.");
    parser.addPositionalArgument("rom-directory", "Directory containing digicolr.zip.");
    const QCommandLineOption probe("probe", "Exit after receiving the given number of distinct frames.", "frames");
    const QCommandLineOption timing("timing-report", "Print MAME's real-time speed and longest tick interval.");
    parser.addOption(probe);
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
}





