#include "pixdevice.h"
#include "emulationspeed.h"
#include "pixaudioqueue.h"
#include "storage.h"

#include <QAudioDeviceInfo>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDateTime>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QTimer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtEndian>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
constexpr int FrameBytes = 128*128*3;
constexpr int CameraBytes = 320*240*2;
constexpr int PixAudioRate = 24000;
// Normally the worker exits immediately. Allow ordered flash and clock
// commits to finish even on storage with slow write barriers.
constexpr int ShutdownTimeoutMs = 10000;
constexpr int AudioBlockBytes = PixAudioRate * 2 * 20 / 1000;
}

PixDevice::PixDevice(const QString &root)
    : root(root)
{
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    QSettings library(QDir(root).filePath("pix-library.ini"), QSettings::IniFormat);
    librarySlot = library.value("selected", "default").toString();
    for (const QString &slot : QStringList{"default", "wave2", "party"}) {
        const auto path = library.value(slot == "default" ? "firmware" : slot).toString();
        if (!path.isEmpty()) pixProfiles.insert(slot, path);
    }
    libraryFirmware = pixProfiles.value(librarySlot);
    mediaTimer.setSingleShot(true);
    mediaTimer.setTimerType(Qt::PreciseTimer);
    connect(&mediaTimer, &QTimer::timeout, this, &PixDevice::pumpMedia);
    audioPump.setTimerType(Qt::PreciseTimer);
    audioPump.setInterval(5);
    connect(&audioPump, &QTimer::timeout, this, &PixDevice::pumpAudio);
    connect(&process, &QProcess::readyReadStandardOutput, this, &PixDevice::readOutput);
    connect(&process, &QProcess::started, this, [this] {
        send('W', QByteArray(1, char(0)));
        if (alarmWake) send('G', QByteArray(1, char(1)));
        if (monitor) send('T', QByteArray(1, char(1)));
        send('F', QByteArray(1, char(foreground ? speed : 1)));
        send('D', QByteArray(1, char(speedFix)));
        backgroundSince = 0;
        if (parked()) send('H');
        else updateBackground();
    });
    connect(&process, &QProcess::readyReadStandardError, this, [this] {
        qInfo().noquote() << QString::fromUtf8(process.readAllStandardError()).trimmed();
    });
    connect(&process, &QProcess::stateChanged, this, [this] { emit changed(); });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        report(tr("Pix process error: %1").arg(process.errorString()));
    });
    connect(&process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, [this](int code, QProcess::ExitStatus exitStatus) {
        const bool wasParked = parked();
        resetMedia();
        parkedAt = 0;
        capture = paused = false;
        catchUpSeconds = 0;
        replayClock.invalidate();
        catchUpSpeed = 0;
        closeCamera();
        closeAudio();
        constexpr int NativeFailure = 3;
        const bool crashed = exitStatus == QProcess::CrashExit || code == NativeFailure;
        if (!stopping && !wasParked && sessionStarted && recoveryAvailable && crashed) {
            if (startSession(sessionFirmware, true))
                return;
        }
        recoveringSession = false;
        if (!stopping && code == 78) report(tr("Cannot load the Pix Python runtime."));
        else if (!stopping && (code || crashed))
            report(tr("Pix stopped unexpectedly. Reopen it from the library to load its last save."));
        emit changed();
    });
    connect(&surface, &PixCameraSurface::pixels, this, [this](const QByteArray &pixels, int generation) {
        if (!camera || !capture || !foreground || generation != surface.currentGeneration()
                || process.bytesToWrite() > CameraBytes)
            return;
        setCameraStatus(tr("Live (surface)"));
        deliverCameraFrame(pixels);
    }, Qt::QueuedConnection);
}

PixDevice::~PixDevice()
{
    stop();
    if (running() && !process.waitForFinished(ShutdownTimeoutMs)) {
        process.kill();
        process.waitForFinished(1000);
    }
}

bool PixDevice::start(const QString &firmware)
{
    return startSession(firmware, false);
}

bool PixDevice::startSession(const QString &firmware, bool recovering)
{
    if (running()) {
        report(tr("The previous Pix session is still closing."));
        return false;
    }
    if (!QFileInfo(firmware).isFile()) {
        report(tr("The Pix firmware file was not found."));
        return false;
    }
    QString script = QString::fromLocal8Bit(qgetenv("TAMA_PIX_WORKER"));
    QString python = QString::fromLocal8Bit(qgetenv("TAMA_PIX_PYTHON"));
#ifdef Q_OS_WIN
    const QDir bundle(QDir(QCoreApplication::applicationDirPath()).filePath("pix"));
    if (script.isEmpty())
        script = bundle.filePath("source/boot_probe.py");
    if (python.isEmpty())
        python = bundle.filePath("runtime/python.exe");
    if (!QFileInfo(python).isFile() && QDir::isAbsolutePath(python)) {
        report(tr("The Pix Python runtime was not found. Extract the entire release ZIP."));
        return false;
    }
#endif
    if (script.isEmpty())
        script = "/usr/share/harbour-tamaemu/pix/boot_probe.py";
    if (!QFileInfo(script).isFile()) {
        report(tr("Pix worker was not found."));
        return false;
    }
    const QString folder = QDir(root).filePath("pix");
    if (!QDir().mkpath(folder)) {
        report(tr("Unable to create the Pix save directory."));
        return false;
    }
    QFile rom(firmware);
    if (!rom.open(QIODevice::ReadOnly)) {
        report(tr("Cannot read Pix firmware: %1").arg(rom.errorString()));
        return false;
    }
    sessionSlot = "default";
    if (rom.size() == 8388608) {
        QCryptographicHash sha(QCryptographicHash::Sha1);
        if (sha.addData(&rom)) {
            const auto digest = sha.result().toHex();
            if (digest == "ecf0710840136e5087ee93b6ab22eac9f9da26a6") sessionSlot = "wave2";
            if (digest == "4c56e84ee96d38ac858608aa75a082fa5109c895") sessionSlot = "party";
        }
    }
    rom.close();
    sessionFirmware = QFileInfo(firmware).canonicalFilePath();
    sessionStarted = false;
    recoveringSession = recovering;
    recoveryAvailable = !recovering;
    const auto save = savePath(sessionFirmware);
    timeKey = "clock/" + QFileInfo(save).completeBaseName();
    QSettings libraryClock(QDir(root).filePath("pix-library.ini"), QSettings::IniFormat);
    // Existing pets must not unexpectedly age across an upgrade.
    const int initial = QFileInfo::exists(save + ".rtc") ? 1 : 0;
    timeMode = qBound(0, libraryClock.value(timeKey, initial).toInt(), 2);
    if (!libraryClock.contains(timeKey)) libraryClock.setValue(timeKey, timeMode);
    devices.clear();
    for (const auto &device : QCameraInfo::availableCameras()) {
        const auto description = device.description();
        if (description.contains("Quest", Qt::CaseInsensitive) ||
            description.contains("Oculus", Qt::CaseInsensitive)) continue;
        devices.append(device);
    }
    selected = -1;
    setCameraStatus(devices.isEmpty() ? tr("No camera detected") : tr("Ready"));
#ifndef Q_OS_WIN
    selected = devices.isEmpty() ? -1 : 0;
#ifdef TAMA_SAILFISH
    // Keep lens order independent of the order Qt enumerates the hardware.
    // A missing entry can still be opened through the Sailfish camera HAL.
    QList<QCameraInfo> lenses{QCameraInfo(), QCameraInfo()};
    for (const auto &device : devices) {
        if (device.position() == QCamera::FrontFace) lenses[1] = device;
        else if (device.position() == QCamera::BackFace) lenses[0] = device;
    }
    devices = lenses;
    selected = 0;
    setCameraStatus(tr("Ready"));
#endif
    for (int i = 0; i < devices.size(); ++i) {
        if (devices[i].position() == QCamera::BackFace) {
            selected = i;
            break;
        }
    }
#endif
    input.clear();
    alarmWaiting = false;
    display = {};
    ++frame;
    emit frameChanged();
    stopping = false;
    capture = paused = false;
    report(recovering ? tr("Restoring Pix from its last save…") : QString());
    QStringList args;
#ifdef TAMA_SAILFISH
    if (python.isEmpty()) {
        python = QCoreApplication::applicationFilePath();
        args << "--pix-worker";
    }
#else
    if (python.isEmpty()) python = QStringLiteral("python3");
#endif
    // RTC files start with firmware identity and checksum, then a Unix timestamp.
    constexpr int RtcTimestampOffset = 8 + 32 + 32;
    constexpr int LegacyRtcSize = RtcTimestampOffset + 8 + 9;
    QFile clock(save + ".rtc");
    qint64 stamp = 0;
    if (clock.open(QIODevice::ReadOnly) && clock.seek(RtcTimestampOffset)) {
        const auto timestamp = clock.read(sizeof(qint64));
        if (timestamp.size() == sizeof(qint64))
            stamp = qMax<qint64>(0, qFromLittleEndian<qint64>(reinterpret_cast<const uchar *>(timestamp.constData())));
    }
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto saved = clock.size() == LegacyRtcSize && stamp <= now / 1000 ? stamp * 1000 : stamp;
    const auto debt = clockGap(now, saved);
    args << "-B" << script << firmware << "--qt-session" << "--save-flash" << save
         << "--active-clock" << QString::number(stamp) << QString::number(debt);
    if (deviceSync && timeMode == 0) args << "--sync-device-clock";
    process.start(python, args);
    return true;
}

void PixDevice::save()
{
    if (running() && !stopping) send('V');
}

void PixDevice::hardwareReset()
{
    if (!running() || stopping || parked() || paused || catchUpSeconds) return;
    setButtons(0);
    closeAudio();
    send('Z');
    resetMedia();
}

void PixDevice::togglePause()
{
    if (!running() || stopping || catchUpSeconds) return;
    paused = !paused;
    resetTiming();
    mediaClock.invalidate();
    if (!paused) mediaTimer.start(0);
    if (paused) {
        send('K', QByteArray(1, char(0)));
        closeAudio();
    }
    send('P', QByteArray(1, char(paused)));
    updateCamera();
    emit changed();
}

void PixDevice::park()
{
    if (!running() || stopping || parked()) return;
    parkedAt = QDateTime::currentMSecsSinceEpoch();
    if (backgroundSince) {
        parkedAt = backgroundSince;
        backgroundSince = 0;
    }
    replayClock.invalidate();
    resetMedia();
    setButtons(0);
    send('I');
    send('H');
    closeCamera();
    closeAudio();
    emit changed();
}

void PixDevice::setClockMode(int mode)
{
    if (timeKey.isEmpty() || mode < 0 || mode > 2 || mode == timeMode) return;
    QSettings settings(QDir(root).filePath("pix-library.ini"), QSettings::IniFormat);
    settings.setValue(timeKey, mode);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        report(tr("Unable to save Pix clock mode."));
        return;
    }
    timeMode = mode;
    send('Y', QByteArray(1, char(deviceSync && timeMode == 0)));
    save();
    emit changed();
}

qint64 PixDevice::clockGap(qint64 now, qint64 saved) const
{
    if (saved <= 0 || saved >= now || timeMode == 2) return 0;
    const qint64 gap = timeMode == 0 ? now - saved
        : qRound64(Storage::applicationDebt(now, saved) * 1000);
    return qBound<qint64>(0, gap, 2592000000LL);
}

void PixDevice::sendElapsed()
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto elapsed = paused ? 0 : clockGap(now, parkedAt);
    QByteArray data(4, '\0');
    qToLittleEndian<quint32>(quint32(qBound<qint64>(0, elapsed, 2592000000LL)), reinterpret_cast<uchar *>(data.data()));
    send('H', data);
}

bool PixDevice::resumeSession(const QString &firmware)
{
    if (!parked() || stopping || !running()
            || QFileInfo(firmware).canonicalFilePath() != sessionFirmware) return false;
    sendElapsed();
    parkedAt = 0;
    send('F', QByteArray(1, char(foreground ? speed : 1)));
    updateBackground();
    updateCamera();
    emit changed();
    return true;
}

void PixDevice::stop()
{
    resetMedia();
    capture = false;
    closeCamera();
    closeAudio();
    if (!running() || stopping)
        return;
    stopping = true;
    if (parked()) sendElapsed();
    send('Q');
    process.closeWriteChannel();
    QTimer::singleShot(ShutdownTimeoutMs, &process, [this, pid = process.processId()] {
        if (stopping && running() && process.processId() == pid)
            process.kill();
    });
}

QString PixDevice::savePath(const QString &firmware) const
{
    const auto identity = QCryptographicHash::hash(firmware.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(root).filePath("pix/" + QString::fromLatin1(identity) + ".tamasave");
}

static QString pixTitle(const QString &slot)
{
    if (slot == "party") return "Tamagotchi Pix Party";
    if (slot == "wave2") return "Tamagotchi Pix Wave 2";
    return "Tamagotchi Pix";
}

static QString pixPreviewPath(const QString &root, const QString &slot)
{
    return QDir(root).filePath(slot == "default" ? "pix/preview.png" : "pix/" + slot + ".png");
}

QString PixDevice::model() const
{
    return pixTitle(running() ? sessionSlot : librarySlot);
}

QVariantList PixDevice::profiles() const
{
    QVariantList result;
    for (auto it = pixProfiles.cbegin(); it != pixProfiles.cend(); ++it) {
        result.append(QVariantMap{{"key", "pix/" + it.key()}, {"name", pixTitle(it.key())},
            {"path", it.value()}, {"image", Storage::previewUrl(pixPreviewPath(root, it.key()))}});
    }
    return result;
}

QUrl PixDevice::preview() const
{
    const auto path = pixPreviewPath(root, librarySlot);
    return Storage::previewUrl(path);
}

void PixDevice::savePreview() const
{
    if (sessionStarted && !display.isNull())
        Storage::writePreview(pixPreviewPath(root, sessionSlot), display);
}

bool PixDevice::changeLibraryEntry(bool erase)
{
    return changeProfile(librarySlot, erase);
}

bool PixDevice::changeProfile(const QString &slot, bool erase)
{
    if (running() || !pixProfiles.contains(slot)) return false;
    const auto path = savePath(pixProfiles.value(slot));
    for (const auto &suffix : {QString(), QStringLiteral(".rtc"), QStringLiteral(".flash"), QStringLiteral(".resume"), QStringLiteral(".resume.key")}) {
        if (QFileInfo::exists(path + suffix) && !QFile::remove(path + suffix)) {
            report(tr("Could not remove the Pix save."));
            return false;
        }
    }
    QFile::remove(pixPreviewPath(root, slot));
    if (erase) {
        QSettings library(QDir(root).filePath("pix-library.ini"), QSettings::IniFormat);
        library.remove(slot == "default" ? "firmware" : slot);
        library.sync();
        if (library.status() != QSettings::NoError) {
            report(tr("Could not remove Pix from the library."));
            return false;
        }
        pixProfiles.remove(slot);
        if (librarySlot == slot) libraryFirmware.clear();
    }
    emit changed();
    return true;
}

void PixDevice::report(const QString &text)
{
    if (message != text) {
        message = text;
        emit changed();
    }
}

QVariantList PixDevice::cameras() const
{
    QVariantList list;
#ifdef TAMA_SAILFISH
    if (running())
        return {tr("Main camera"), tr("Front camera")};
#endif
    for (const auto &device : devices) {
        QString name = device.description();
        if (device.position() == QCamera::FrontFace)
            name = tr("Front camera");
        else if (device.position() == QCamera::BackFace)
            name = tr("Main camera");
        list.append(name);
    }
    return list;
}

void PixDevice::selectCamera(int index)
{
    if (index >= -1 && index < cameras().size() && selected != index) {
        closeCamera();
        send('I');
        selected = index;
        emit changed();
        updateCamera();
    }
}

void PixDevice::setSpeed(int multiplier)
{
    const int next = emulationSpeed(multiplier);
    if (speed == next) return;
    speed = next;
    resetTiming();
    mediaClock.invalidate();
    if (speed != 1) closeAudio();
    send('F', QByteArray(1, char(foreground ? speed : 1)));
}

void PixDevice::setKeepDisplayOn(bool enabled)
{
    keepDisplayOn = enabled;
    send('L', QByteArray(1, char(enabled && foreground)));
}

void PixDevice::setAlarmWake(bool enabled)
{
    if (alarmWake == enabled) return;
    alarmWake = enabled;
    if (running()) send('G', QByteArray(1, char(enabled)));
    updateBackground();
}

void PixDevice::setDeviceSync(bool enabled)
{
    if (deviceSync == enabled) return;
    deviceSync = enabled;
    send('Y', QByteArray(1, char(deviceSync && timeMode == 0)));
}

void PixDevice::updateBackground()
{
#ifdef TAMA_SAILFISH
    if (!running() || stopping || parked()) return;
    if (!foreground && !alarmWake) {
        if (!backgroundSince) {
            backgroundSince = QDateTime::currentMSecsSinceEpoch();
            send('H');
        }
    } else if (backgroundSince) {
        QByteArray data(4, '\0');
        const auto gap = paused ? 0 : clockGap(QDateTime::currentMSecsSinceEpoch(), backgroundSince);
        qToLittleEndian<quint32>(quint32(gap), reinterpret_cast<uchar *>(data.data()));
        send('H', data);
        backgroundSince = 0;
    }
#endif
}

void PixDevice::setSpeedFix(bool enabled)
{
    if (speedFix == enabled) return;
    speedFix = enabled;
    closeAudio();
    send('D', QByteArray(1, char(enabled)));
}

void PixDevice::setActive(bool on)
{
    if (foreground == on)
        return;
    foreground = on;
    updateBackground();
    resetTiming();
    if (parked()) return;
    send('F', QByteArray(1, char(on ? speed : 1)));
    setKeepDisplayOn(keepDisplayOn);
    if (!on) {
        setButtons(0);
        send('I');
        closeAudio();
    }
    updateCamera();
}

void PixDevice::setVolume(int percent)
{
    volume = qBound(0, percent, 100);
    if (!volume)
        closeAudio();
    else if (audio)
        audio->setVolume(volume / 100.0);
}

void PixDevice::openAudio()
{
    audioAttempted = true;
    const auto device = QAudioDeviceInfo::defaultOutputDevice();
    if (device.isNull())
        return;
    QAudioFormat format;
    format.setCodec("audio/pcm");
    format.setSampleSize(16);
    format.setSampleType(QAudioFormat::SignedInt);
    format.setByteOrder(QAudioFormat::LittleEndian);
    for (int rate : {PixAudioRate, 48000, 44100, device.preferredFormat().sampleRate()}) {
        if (rate <= 0 || rate > 192000)
            continue;
        format.setSampleRate(rate);
        for (int channels : {1, 2}) {
            format.setChannelCount(channels);
            if (!device.isFormatSupported(format))
                continue;
            audio.reset(new QAudioOutput(device, format));
            audio->setVolume(volume / 100.0);
            audio->setBufferSize(rate * channels * 2 * (speedFix ? 80 : 100) / 1000);
            audioSink = audio->start();
            if (audioSink && audio->error() == QAudio::NoError) {
                audioRate = rate;
                audioChannels = channels;
                connect(audio.get(), &QAudioOutput::stateChanged, this, [this](QAudio::State state) {
                    if (state == QAudio::ActiveState) audioPrimed = true;
                    if (state == QAudio::IdleState && audioPrimed) {
                        audioPrimed = false;
                        if (monitor && foreground && !paused && !stopping && !parked() && speed == 1)
                            ++underruns;
                    }
                });
                qInfo() << "Pix audio:" << device.deviceName() << rate << "Hz," << channels << "channels";
                return;
            }
            audioSink = nullptr;
            audio.reset();
        }
    }
    qWarning("Pix audio: no supported PCM output.");
}

void PixDevice::closeAudio()
{
    audioStart = -1;
    audioPrimed = false;
    audioPump.stop();
    audioQueue.clear();
    updateFlow();
    audioSink = nullptr;
    audio.reset();
    audioPhase = 0;
    audioAttempted = false;
}

void PixDevice::queueAudio(const QByteArray &pcm)
{
    if (parked() || !foreground || stopping || paused || !volume || speed != 1)
        return;
    if (!audioAttempted)
        openAudio();
    if (!audioSink)
        return;
    if (audioRate == PixAudioRate && audioChannels == 1) {
        audioQueue += pcm;
    } else {
        // Keep fractional sample progress across the 20 ms blocks.
        for (int offset = 0; offset < pcm.size(); offset += 2) {
            audioPhase += audioRate;
            while (audioPhase >= PixAudioRate) {
                for (int channel = 0; channel < audioChannels; ++channel)
                    audioQueue.append(pcm.constData() + offset, 2);
                audioPhase -= PixAudioRate;
            }
        }
    }
    pumpAudio();
    updateFlow();
    if (!audioQueue.isEmpty() && !audioPump.isActive())
        audioPump.start();
}

void PixDevice::pumpAudio()
{
    if (!audioSink || audio->state() == QAudio::StoppedState) {
        audioPump.stop();
        audioQueue.clear();
        updateFlow();
        return;
    }
    const int frameBytes = audioChannels * 2;
    if (!audioPrimed && !audioQueue.isEmpty()
            && audioQueue.size() < audioRate * frameBytes * (speedFix ? 40 : 80) / 1000)
        return;
    int count = qMin(audioQueue.size(), audio->bytesFree()) / frameBytes * frameBytes;
#ifdef Q_OS_WIN
    // Keep a full wave output period together to avoid gaps at block boundaries.
    const int period = qMax(frameBytes, audio->periodSize() / frameBytes * frameBytes);
    count = count / period * period;
#endif
    if (count > 0) {
        const qint64 written = audioSink->write(audioQueue.constData(), count);
        if (monitor && written > 0) pcmBytes += written;
        if (written > 0)
            audioQueue.remove(0, int(written));
    }
    if (audioQueue.isEmpty())
        audioPump.stop();
    updateFlow();
}

void PixDevice::updateCamera()
{
    if (parked() || !running() || !foreground || paused || !capture || selected < 0) {
        closeCamera();
        if (capture && foreground && selected < 0)
            report({});
        return;
    }
    if (camera || previewToken)
        return;
#ifdef TAMA_SAILFISH
    if (nativeCamera) return;
    if (devices.at(selected).isNull()) {
        startNativeCamera();
        return;
    }
    // Let Qt Quick negotiate the phone's texture-backed camera preview.
    // Only the rendered viewfinder is read back, never the application window.
    surface.reset();
    previewToken = surface.currentGeneration();
    const int token = previewToken;
    setCameraStatus(tr("Starting preview"));
    emit previewChanged();
    QTimer::singleShot(3500, this, [this, token] {
        if (previewToken == token && lastCameraFrame.isEmpty())
            previewFailed(token, tr("Preview timeout"));
    });
#else
    startSurfaceCamera();
#endif
}

QString PixDevice::previewDevice() const
{
    return previewToken && selected >= 0 ? devices.at(selected).deviceName() : QString();
}

void PixDevice::setCameraStatus(const QString &text)
{
    if (cameraStatus == text) return;
    cameraStatus = text;
    emit cameraStatusChanged();
}

void PixDevice::deliverCameraFrame(const QByteArray &pixels)
{
    if (pixels.size() != CameraBytes || process.bytesToWrite() > CameraBytes) return;
    const bool selfie = selected >= 0 && selected < devices.size() &&
#ifdef TAMA_SAILFISH
        selected == 1;
#else
        devices.at(selected).position() == QCamera::FrontFace;
#endif
    const auto frame = selfie && mirrorSelfieCamera ? PixCameraSurface::mirrorYuyv(pixels) : pixels;
    if (lastCameraFrame != frame) {
        lastCameraFrame = frame;
        send('I', frame);
    }
    if (!message.isEmpty()) report({});
}

void PixDevice::previewFrame(int token, const QImage &image)
{
    if (!token || token != previewToken || !capture || !foreground || paused || parked() ||
        !running() || image.isNull() || process.bytesToWrite() > CameraBytes) return;
    const auto frame = QVideoFrame(image.convertToFormat(QImage::Format_RGB32));
#ifdef TAMA_SAILFISH
    const int rotation = PixCameraSurface::callbackRotation(selected);
#else
    const int rotation = devices.at(selected).orientation();
#endif
    const auto pixels = PixCameraSurface::pack(frame, rotation, false);
    if (pixels.isEmpty()) return;
    deliverCameraFrame(pixels);
    setCameraStatus(tr("Live (preview)"));
}

void PixDevice::previewFailed(int token, const QString &reason)
{
    if (!token || token != previewToken) return;
    // Release the QML camera before opening the CPU-backed fallback.
    QTimer::singleShot(0, this, [this, token, reason] {
        if (token != previewToken) return;
        closeCamera();
        send('I');
        setCameraStatus(reason);
        const int generation = surface.currentGeneration();
        QTimer::singleShot(250, this, [this, generation] {
            if (generation == surface.currentGeneration() && !previewToken && !camera &&
                running() && !parked() && foreground && !paused && capture && selected >= 0)
#ifdef TAMA_SAILFISH
                startNativeCamera();
#else
                startSurfaceCamera();
#endif
        });
    });
}

void PixDevice::startSurfaceCamera()
{
    const auto device = devices[selected];
    surface.setRotation(device.orientation());
    camera.reset(new QCamera(device));
    connect(camera.get(), static_cast<void (QCamera::*)(QCamera::Error)>(&QCamera::error),
            this, [this](QCamera::Error) {
        if (camera) {
            setCameraStatus(camera->errorString().isEmpty() ? tr("Camera error") : camera->errorString());
            // The worker generates a frame whenever no live source is supplied.
            send('I');
            lastCameraFrame.clear();
        }
    });
    camera->setViewfinder(&surface);
    camera->start();
}

#ifdef TAMA_SAILFISH
void PixDevice::startNativeCamera(bool retry)
{
    if (nativeCamera || selected < 0 || !capture || paused || parked() || !foreground) return;
    auto *source = new QProcess(this);
    nativeCamera = source;
    nativeFrames.clear();
    setCameraStatus(retry ? tr("Opening GStreamer") : tr("Opening DroidMedia"));
    connect(source, &QProcess::readyReadStandardOutput, this, [this, source] {
        if (nativeCamera != source) return;
        nativeFrames += source->readAllStandardOutput();
        const int complete = nativeFrames.size() / CameraBytes;
        if (!complete) return;
        QByteArray pixels;
        if (foreground && capture && !paused && !parked() && running()) {
            if (process.bytesToWrite() <= CameraBytes)
                pixels = PixCameraSurface::packDirect(
                    nativeFrames.constData() + (complete - 1) * CameraBytes, selected);
        }
        nativeFrames.remove(0, complete * CameraBytes);
        if (!pixels.isEmpty()) {
            deliverCameraFrame(pixels);
            setCameraStatus(tr("Live (direct)"));
        }
    });
    connect(source, &QProcess::readyReadStandardError, this, [source] {
        qWarning().noquote() << source->readAllStandardError().trimmed();
    });
    connect(source, &QProcess::errorOccurred, this, [this, source](QProcess::ProcessError) {
        if (source == nativeCamera) setCameraStatus(source->errorString());
    });
    connect(source, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, [this, source, retry](int code, QProcess::ExitStatus status) {
        if (nativeCamera != source) return;
        lastCameraFrame.clear();
        send('I');
        // The HAL may still be releasing the previous lens after a switch.
        // closeCamera invalidates the process identity on pause or reselection.
        if (retry && (status == QProcess::CrashExit || (code >= 2 && code <= 8) ||
                      (code >= 12 && code <= 15))) {
            setCameraStatus(tr("Retrying camera"));
            QTimer::singleShot(1100, source, [this, source] {
                if (nativeCamera != source) return;
                nativeCamera = nullptr;
                source->deleteLater();
                startNativeCamera(false);
            });
            return;
        }
        if (status == QProcess::CrashExit) {
            setCameraStatus(tr("DroidMedia crash (%1)").arg(code));
            return;
        }
        switch (code) {
        case 2: setCameraStatus(tr("Pipeline unavailable")); break;
        case 3: setCameraStatus(tr("No video sink")); break;
        case 4: setCameraStatus(tr("No frames")); break;
        case 5: setCameraStatus(tr("Invalid frame")); break;
        case 6: setCameraStatus(tr("GStreamer API unavailable")); break;
        case 7: setCameraStatus(tr("Missing GStreamer")); break;
        case 8: setCameraStatus(tr("Missing GstApp")); break;
        case 12: setCameraStatus(tr("Camera init failed")); break;
        case 13: setCameraStatus(tr("Camera open failed")); break;
        case 14: setCameraStatus(tr("Preview start failed")); break;
        case 15: setCameraStatus(tr("Stream error")); break;
        case 16: setCameraStatus(tr("Lens unavailable")); break;
        case 17: setCameraStatus(tr("Camera busy")); break;
        case 18: setCameraStatus(tr("Unsupported preview format")); break;
        case 19: setCameraStatus(tr("Raw preview failed")); break;
        case 20: setCameraStatus(tr("No raw frames")); break;
        case 21: setCameraStatus(tr("Libhybris unavailable")); break;
        case 22: setCameraStatus(tr("Android DroidMedia unavailable")); break;
        case 23: setCameraStatus(tr("Android runtime unavailable")); break;
        case 24: setCameraStatus(tr("Missing media init")); break;
        case 25: setCameraStatus(tr("Missing media deinit")); break;
        case 26: setCameraStatus(tr("Missing host free")); break;
        case 30: case 31: case 32: case 33: case 34: case 35:
        case 36: case 37: case 38: case 39: case 40: case 41: {
            static const char *const symbols[] = {
                "disconnect", "stop_preview", "unlock", "set_preview_callback_flags",
                "set_callbacks", "get_parameters", "get_number_of_cameras", "get_info",
                "connect", "lock", "set_parameters", "start_preview"
            };
            setCameraStatus(tr("Missing %1").arg(QString::fromLatin1(symbols[code - 30])));
            break;
        }
        default: setCameraStatus(tr("Camera stopped (%1)").arg(code)); break;
        }
    });
    source->start(QCoreApplication::applicationFilePath(),
                  {"--pix-worker", "-B", "/usr/share/harbour-tamaemu/pix/sailfish_camera.py",
                   QString::number(selected), retry ? QStringLiteral("gst") : QStringLiteral("raw")});
}
#endif

void PixDevice::closeCamera()
{
#ifdef TAMA_SAILFISH
    if (nativeCamera) {
        auto *source = nativeCamera;
        nativeCamera = nullptr;
        nativeFrames.clear();
        source->closeWriteChannel();
        // A slow driver shutdown must never block the UI or the firmware.
        QTimer::singleShot(1000, source, [source] {
            if (source->state() != QProcess::NotRunning) source->kill();
            source->deleteLater();
        });
    }
#endif
    if (previewToken) {
        previewToken = 0;
        surface.reset();
        emit previewChanged();
    }
    if (camera) {
        camera->stop();
        camera.reset();
        surface.reset();
    }
    lastCameraFrame.clear();
}

void PixDevice::send(char kind, const QByteArray &data)
{
    if (process.state() == QProcess::Running) {
        QByteArray packet(5, '\0');
        packet[0] = kind;
        qToLittleEndian<quint32>(data.size(), reinterpret_cast<uchar *>(packet.data()+1));
        process.write(packet + data);
    }
}

void PixDevice::setButtons(int mask)
{
    if (!mask || (!parked() && !catchUpSeconds)) send('K', QByteArray(1, char(mask & 15)));
}
void PixDevice::tap(int button) { if (!parked() && !catchUpSeconds && !paused && button >= 0 && button < 4) send('B', QByteArray(1, char(button))); }
void PixDevice::swipe(int direction)
{
    if (!parked() && !catchUpSeconds && !paused && direction >= 0 && direction <= 2)
        send('S', QByteArray(1, char(direction)));
}

void PixDevice::readOutput()
{
    input += process.readAllStandardOutput();
    const bool wasCapturing = capture;

    while (input.size() >= 5) {
        const char kind = input[0];
        const auto length = qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(input.constData()+1));
        const bool timed = kind == 'a' || kind == 'f';
        const unsigned prefix = timed ? 8 : 0;
        if (!(((kind == 'F' || kind == 'f') && length == FrameBytes + prefix) || (kind == 'C' && length == 1)
              || (kind == 'R' && length == 4)
              || (kind == 'N' && length == 4)
              || (kind == 'J' && length == 1)
              || (kind == 'T' && length == 32)
              || ((kind == 'A' || kind == 'a') && length > prefix && length <= AudioBlockBytes + prefix && length % 2 == 0))) {
            report(tr("Invalid data from the Pix worker."));
            stop();
            input.clear();
            return;
        }
        if (input.size() < 5 + int(length))
            break;
        if (timed || kind == 'F' || kind == 'A') {
            const qint64 tick = timed ? qFromLittleEndian<qint64>(
                reinterpret_cast<const uchar *>(input.constData()+5)) : -1;
            const auto payload = input.mid(5 + prefix, int(length - prefix));
            input.remove(0, 5 + length);
            if (stopping || parked()) continue;
            // The output device clocks PCM. Never queue it behind a texture upload.
            if (kind == 'A' || kind == 'a') {
                queueAudio(payload);
            } else {
                if (monitor) ++lcdFrames;
                media.enqueue(Media{tick, payload});
            }
            continue;
        } else if (kind == 'J') {
            alarmWaiting = input[5] != 0;
            emit changed();
        } else if (kind == 'N') {
            const auto p = reinterpret_cast<const uchar *>(input.constData()+5);
            const int hunger = qFromLittleEndian<quint16>(p);
            const int happy = qFromLittleEndian<quint16>(p+2);
            if (!stopping && !paused && !parked() && (hunger || happy)
                    && hunger <= 900 && happy <= 900) {
                emit careCall(hunger, happy);
            }
        } else if (kind == 'T') {
            if (monitor && foreground && !paused && !parked() && !stopping && !catchUpSeconds && speed == 1)
                sampleTiming(reinterpret_cast<const uchar *>(input.constData()+5));
        } else if (kind == 'R') {
            resetTiming();
            mediaClock.invalidate();
            const int left = int(qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(input.constData()+5)));
            // The first report may include a partial second. Measure only
            // between full second boundaries, averaging over several packets.
            if (!left || !catchUpSeconds || left > catchUpSeconds) {
                replayClock.invalidate();
                catchUpSpeed = 0;
            } else if (!replayClock.isValid()) {
                replayClock.start();
                replayStart = left;
                catchUpSpeed = 0;
            } else if (replayStart - left >= 3 && replayClock.elapsed() >= 500) {
                catchUpSpeed = 1000.0 * (replayStart - left) / replayClock.restart();
                replayStart = left;
            }
            catchUpSeconds = left;
            emit changed();

        } else {
            capture = input[5] != '\0';
        }
        input.remove(0, 5 + length);
    }
    // Camera drivers can pump events during stop/start. Consume the worker
    // packets first and reconcile the latest capture state outside readyRead.
    if (capture != wasCapturing) {
        QTimer::singleShot(0, this, [this] {
            updateCamera();
            if (!capture)
                report({});
        });
    }
    updateFlow();
    if (!mediaTimer.isActive()) pumpMedia();
}

void PixDevice::setTimingEnabled(bool enabled)
{
    if (monitor == enabled) return;
    monitor = enabled;
    resetTiming();
    if (running()) send('T', QByteArray(1, char(enabled)));
    emit timingEnabledChanged();
}

void PixDevice::resetTiming()
{
    hostClock.invalidate();
    if (!monitor) return;
    timingText = tr("Waiting for 1× playback…");
    emit timingTextChanged();
}

void PixDevice::sampleTiming(const uchar *data)
{
    const qint64 board = qFromLittleEndian<qint64>(data);
    const qint64 cpu = qFromLittleEndian<qint64>(data+8);
    const qint64 irq = qFromLittleEndian<qint64>(data+16);
    const qint64 real = qFromLittleEndian<qint64>(data+24);
    const qint64 played = audioSink ? audio->processedUSecs() : -1;
    // Cumulative rates smooth out pipe buffering and individual render stalls.
    if (!hostClock.isValid() || board <= boardStart || cpu < cpuStart || irq < irqStart
            || real <= realStart || (played >= 0 && audioStart < 0)) {
        hostClock.start();
        boardStart = board;
        cpuStart = cpu;
        lastCpu = cpu;
        irqStart = irq;
        realStart = real;
        audioStart = played;
        pcmBytes = lcdFrames = syncedFrames = 0;
        previousHost = previousFrames = previousSync = 0;
        previousReal = real;
        underruns = 0;
        return;
    }
    const double seconds = (real - realStart) / 1e6;
    const double host = hostClock.elapsed() / 1000.0;
    if (host <= 0) return;
    const auto fmt = [](double value) { return QString::number(value, 'f', 2); };
    const QString playback = audioStart >= 0 && played >= audioStart
            ? fmt((played - audioStart) / 1e6) : QStringLiteral("—");
    timingText = tr("Real %1 s   CPU %2 s   %3%\nSysTick %4/s   Board %5 s\nPCM %6 s   Played %7 s\nLCD %8 fps   Qt sync %9 fps")
            .arg(fmt(seconds), fmt((cpu - cpuStart) / 1e6), fmt((cpu - cpuStart) / 1e4 / seconds),
                 fmt((irq - irqStart) / seconds), fmt((board - boardStart) / 1000.0),
                 fmt(pcmBytes / (2.0 * audioRate * audioChannels)), playback,
                 fmt(lcdFrames / host), fmt(syncedFrames / host));
    const qint64 now = hostClock.elapsed();
    if (now > previousHost && real > previousReal) {
        const double scale = 1000.0 / (now - previousHost);
        timingText += tr("\nNow %1%   FPS %2/%3   Idle %4")
                .arg(fmt((cpu - lastCpu) * 100.0 / (real - previousReal)),
                     fmt((lcdFrames - previousFrames) * scale),
                     fmt((syncedFrames - previousSync) * scale), QString::number(underruns));
        previousHost = now;
        previousFrames = lcdFrames;
        previousSync = syncedFrames;
        previousReal = real;
        lastCpu = cpu;
    }
    emit timingTextChanged();
}

void PixDevice::resetMedia()
{
    resetTiming();
    mediaTimer.stop();
    mediaClock.invalidate();
    media.clear();
    disconnect(syncConnection);
    ++syncId;
    awaitingSync = false;
    if (throttled) send('W', QByteArray(1, char(0)));
    throttled = false;
}

void PixDevice::updateFlow()
{
    if (!running() || stopping || parked()) return;
    const bool hold = PixAudio::backpressure(throttled, audioQueue.size(),
                                             audioRate, audioChannels, media.size());
    if (hold != throttled) {
        throttled = hold;
        send('W', QByteArray(1, char(hold)));
    }
}

void PixDevice::pumpMedia()
{
    if (paused) return;
    while (!media.isEmpty()) {
        const auto &next = media.head();
        auto *item = qobject_cast<QQuickItem *>(lcdItem.data());
        auto *window = item && item->isVisible() && foreground ? item->window() : nullptr;
        if (window && !window->isExposed()) window = nullptr;
        if (awaitingSync && window) {
            // Recheck visibility if the application is hidden mid-frame.
            mediaTimer.start(40);
            window->update();
            return;
        }
        if (next.tick >= 0 && speed == 1) {
            if (!mediaClock.isValid() || next.tick < lastMediaTick) {
                mediaBase = next.tick;
                mediaClock.start();
            }
            const qint64 delta = next.tick - mediaBase - mediaClock.elapsed();
            if (delta > 0) {
                mediaTimer.start(int(qMin<qint64>(delta, 1000)));
                return;
            }
            if (delta < -40) mediaBase += delta;
            lastMediaTick = next.tick;
        }
        const auto packet = media.dequeue();
        disconnect(syncConnection);
        const auto id = ++syncId;
        awaitingSync = window != nullptr;
        if (window) {
            // Wait until Qt Quick has taken the texture before replacing it.
            syncConnection = connect(window, &QQuickWindow::afterSynchronizing, this, [this, id] {
                if (id != syncId || !awaitingSync) return;
                if (monitor) ++syncedFrames;
                disconnect(syncConnection);
                awaitingSync = false;
                if (!media.isEmpty()) mediaTimer.start(0);
            }, Qt::QueuedConnection);
        }
        showFrame(packet.bytes);
        updateFlow();
        if (!media.isEmpty()) mediaTimer.start(0);
        return;
    }
    updateFlow();
}

void PixDevice::showFrame(const QByteArray &pixels)
{
    display = QImage(128, 128, QImage::Format_RGB888);
    std::memcpy(display.bits(), pixels.constData(), FrameBytes);
    if (!sessionStarted && !stopping) {
        sessionStarted = true;
        if (recoveringSession) {
            recoveringSession = false;
            report({});
        }
        if (libraryFirmware != sessionFirmware || librarySlot != sessionSlot) {
            QSettings library(QDir(root).filePath("pix-library.ini"), QSettings::IniFormat);
            // A raw BIN launched in RC114 may still occupy the generic slot.
            const bool migrate = sessionSlot != "default" && pixProfiles.value("default") == sessionFirmware;
            if (migrate) library.remove("firmware");
            library.setValue(sessionSlot == "default" ? "firmware" : sessionSlot, sessionFirmware);
            library.setValue("selected", sessionSlot);
            library.sync();
            if (library.status() == QSettings::NoError) {
                if (migrate) pixProfiles.remove("default");
                libraryFirmware = sessionFirmware;
                librarySlot = sessionSlot;
                pixProfiles.insert(librarySlot, sessionFirmware);
                savePreview();
                emit changed();
            } else report(tr("Could not add Pix to the library."));
        }
        emit sessionReady();
        // The first library write can block before the first image is visible.
        // Start its viewing interval here, once per session.
        if (mediaClock.isValid() && speed == 1) {
            mediaBase = lastMediaTick;
            mediaClock.restart();
        }
    }
    ++frame;
    emit frameChanged();
}
