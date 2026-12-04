#include "digimon.h"
#include "storage.h"
#include "p1core.h"
#include "../backends/digicolr/lcdprotocol.h"

#include <QDir>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QAudioOutput>
#include <QAudioDeviceInfo>
#include <QFile>
#include <QFileInfo>
#include <QDomDocument>
#include <QPainter>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QSvgRenderer>
#include <QtEndian>
#include <cmath>
#include <algorithm>

namespace {
constexpr int StartupTimeoutMs = 45000;
constexpr int FrameTimeoutMs = 10000;
constexpr int ShutdownTimeoutMs = 8000;

// Preserve the indices saved in existing device profiles.
const QVector<QRgb> LcdPalette[] = {
    {}, {0x000000}, {0xa62e4a}, {0xe4b900}, {0x216c55}, {0xd65b12},
    {0xff6e61, 0xff9a57, 0xffe057},            // Tokyo Sunrise
    {0xffd9b8, 0xffc29e, 0xff8fa2},            // Peach Blossom
    {0xff6e61, 0xf4a462, 0x2e87ad},            // Twilight
    {0x121235, 0xff2e94, 0x28efff, 0xd000ed},  // Cyber Neon Night
    {0x73b4e9, 0x8e92da, 0xad69c9, 0xcd40b5, 0xec1ea8},
    {0xe85eed, 0xd574c9, 0xc18e9b, 0xaaa870, 0x95c049},
};

QRgb lcdInk(const QVector<QRgb> &stops, int y, int height)
{
    if (stops.size() == 1 || height <= 1) return stops.first();
    const int span = height - 1;
    const int position = y * (stops.size() - 1);
    const int left = position / span;
    if (left == stops.size() - 1) return stops.last();
    const auto a = stops.at(left);
    const auto b = stops.at(left + 1);
    const int weight = position % span;
    const auto blend = [span, weight](int from, int to) {
        return (from * (span - weight) + to * weight + span / 2) / span;
    };
    return qRgb(blend(qRed(a), qRed(b)), blend(qGreen(a), qGreen(b)),
                blend(qBlue(a), qBlue(b)));
}
const char *const ids[] = {"digimon", "digimonv2", "digimonv3", "digicolr", "connectionv3", "tama", "tamag2", "tamaang"};
const char *const names[] = {"Digital Monster Ver. 1", "Digital Monster Ver. 2",
                             "Digital Monster Ver. 3", "Digital Monster Color Ver. 1",
                             "Tamagotchi Connection V3", "Tamagotchi Gen 1 (English)",
                             "Tamagotchi Gen 2 (Japanese)", "Tamagotchi Angel (Japanese)"};

int indexOf(const QString &id)
{
    for (int i = 0; i < int(sizeof(ids) / sizeof(ids[0])); ++i)
        if (id == QLatin1String(ids[i])) return i;
    return -1;
}

bool copyFile(const QString &source, const QString &target)
{
    QFile in(source);
    QSaveFile out(target);
    if (!in.open(QIODevice::ReadOnly) || in.size() <= 0 || in.size() > 32 * 1024 * 1024 ||
        !out.open(QIODevice::WriteOnly)) return false;
    const QByteArray bytes = in.readAll();
    return bytes.size() == in.size() && out.write(bytes) == bytes.size() && out.commit();
}

bool isEnglishColorArchive(const QString &path)
{
    // This exact archive contains the tested V1 English graphics and the
    // original internal ROM. Other imports still go through MAME verification.
    const auto expected = QByteArray::fromHex("4b34334c68e35abfd64ab52274245e58585cc534b8551142874aeff54933df81");
    QFile archive(path);
    if (!archive.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&archive) && hash.result() == expected;
}

QImage classicSymbols(const QByteArray &svg, bool classicTama)
{
    QDomDocument document;
    if (!document.setContent(svg)) return {};
    QDomElement root = document.documentElement();
    QDomElement segments;
    for (auto element = root.firstChildElement("g"); !element.isNull(); element = element.nextSiblingElement("g")) {
        if (element.attribute("inkscape:label") == "segs") {
            segments = element;
            break;
        }
    }
    if (segments.isNull()) return {};
    for (auto element = root.firstChildElement(); !element.isNull();) {
        const auto next = element.nextSiblingElement();
        if (element != segments && element.tagName() != "defs") root.removeChild(element);
        element = next;
    }
    // The eight special segments share the SVG with the 32×16 dot matrix.
    const QStringList icons = classicTama
        ? QStringList{"0.8", "1.8", "2.8", "3.8", "12.28", "13.28", "14.28", "15.28"}
        : QStringList{"15.38", "15.39", "15.28", "0.11", "0.10", "0.9", "0.0", "15.37"};
    for (auto element = segments.firstChildElement(); !element.isNull();) {
        const auto next = element.nextSiblingElement();
        if (!icons.contains(element.firstChildElement("title").text().trimmed()))
            segments.removeChild(element);
        element = next;
    }
    QSvgRenderer renderer(document.toByteArray());
    if (!renderer.isValid()) return {};
    QImage image(320, 310, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(image.rect(), QColor("#252120"));
    return image;
}

bool decodeSnapshot(const QByteArray &line, QImage &image, const QImage &symbols)
{
    const int widthEnd = line.indexOf(' ', 10);
    const int heightEnd = line.indexOf(' ', widthEnd + 1);
    if (widthEnd < 0 || heightEnd < 0) return false;
    const int width = line.mid(10, widthEnd - 10).toInt();
    const int height = line.mid(widthEnd + 1, heightEnd - widthEnd - 1).toInt();
    if (width < 1 || width > 400 || height < 1 || height > 400) return false;
    const int count = width * height * 4;
    QByteArray compressed(4, '\0');
    qToBigEndian<quint32>(count, reinterpret_cast<uchar *>(compressed.data()));
    compressed += QByteArray::fromHex(line.mid(heightEnd + 1));
    const QByteArray output = qUncompress(compressed);
    if (output.size() != count) return false;
    // The verified classic sets have a flat LCD substrate. Use the
    // upper-left corner as the off level, including MAME's colour adjustment.
    const auto *pixels = reinterpret_cast<const uchar *>(output.constData());
    const int offLevel = qGreen(qFromLittleEndian<quint32>(pixels));
    image = QImage(width, height, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < height; ++y) {
        auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x, pixels += 4) {
            const int level = qGreen(qFromLittleEndian<quint32>(pixels));
            const int alpha = offLevel > 0 ? qMax(0, (offLevel - level) * 255 / offLevel) : 0;
            row[x] = qPremultiply(qRgba(37, 33, 32, alpha));
        }
    }
    if (!symbols.isNull()) {
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
        painter.setOpacity(0.25);
        painter.drawImage(image.rect(), symbols);
    }
    return true;
}
}

Digimon::Digimon(const QString &path) : root(path + "/digimon")
{
    engine = QString::fromLocal8Bit(qgetenv("TAMA_DIGIMON_ENGINE"));
#ifdef Q_OS_WIN
    if (engine.isEmpty()) engine = QCoreApplication::applicationDirPath() + "/engine/mame.exe";
#else
    if (engine.isEmpty()) engine = "/usr/libexec/harbour-tamaemu/mame";
#endif
    watchdog.setSingleShot(true);
    inputRetry.setSingleShot(true);
    inputRetry.setInterval(8);
    connect(&inputRetry, &QTimer::timeout, this, &Digimon::sendInput);
    audioPump.setTimerType(Qt::PreciseTimer);
    audioPump.setInterval(4);
    connect(&audioPump, &QTimer::timeout, this, [this] {
        if ((id == "digicolr" || usesEpsonCore()) && (phase == Booting || running())) renderColorAudio();
        pumpAudio();
    });
    connectionTimer.setTimerType(Qt::PreciseTimer);
    connectionTimer.setInterval(4);
    connect(&connectionTimer, &QTimer::timeout, this, [this] { if (usesEpsonCore()) advanceP1(); else advanceConnection(); });
    connectionPaintTimer.setInterval(16);
    connect(&connectionPaintTimer, &QTimer::timeout, this, [this] { if (usesEpsonCore()) paintP1(); else paintConnection(); });
    connect(&watchdog, &QTimer::timeout, this, [this] {
        switch (phase) {
        case Checking: fail(tr("Digimon ROM verification timed out.")); break;
        case Booting: fail(tr("The emulator core did not produce an LCD frame at startup.")); break;
        case Playing: fail(tr("The emulator core stopped sending LCD updates.")); break;
        case Stopping: fail(tr("The emulator core timed out while shutting down.")); break;
        case Idle: break;
        }
    });
    connect(&process, &QProcess::readyReadStandardOutput, this, &Digimon::receive);
    connect(&process, &QProcess::readyReadStandardError, this, [this] {
        const QByteArray output = process.readAllStandardError();
        if (phase != Checking && !output.isEmpty()) qWarning("%s", output.constData());
    });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            qWarning() << "Digimon engine failed to start:" << process.errorString();
            fail(tr("Could not start the emulator core."));
        }
    });
    connect(&process, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, [this](int code, QProcess::ExitStatus status) {
        watchdog.stop();
        inputRetry.stop();
        if (phase == Checking) {
            if (status != QProcess::NormalExit || code != 0) {
                fail(tr("The ROM archive does not match the selected device."));
                return;
            }
            if (incoming && !copyFile(checkingPath, romPath(id))) {
                fail(tr("Could not store the firmware."));
                return;
            }
            incoming.reset();
            launch();
            return;
        }
        if (phase == Stopping && status == QProcess::NormalExit && code == 0) {
            QDir saves(root + "/" + id + "/sta/" + id);
            for (const QString &file : saves.entryList({"pending-replay-*.sta"}, QDir::Files)) {
                bool valid = false;
                const auto offset = file.mid(15, file.size() - 19).toLongLong(&valid);
                if (!valid) continue;
                const auto start = process.processEnvironment().value("DMC_REPLAY_START_MS").toLongLong();
                const QString checkpoint = QStringLiteral("replay-%1.sta").arg(Storage::replayTimestamp(start, offset));
                if (QFileInfo(saves.filePath(file)).size() > 32 && saves.rename(file, checkpoint)) {
                    for (const QString &previous : saves.entryList({"replay-*.sta"}, QDir::Files))
                        if (previous != checkpoint) saves.remove(previous);
                }
            }
        }
        incoming.reset();
        audio.reset();
        audioSink = nullptr;
        audioPcm.clear();
        audioPump.stop();
        if (retrySleepReplay && phase != Stopping && phase != Idle) {
            launch(false);
            return;
        }
        if (phase != Stopping && phase != Idle) {
            notice = tr("The emulator core exited (code %1).").arg(code);
            qWarning() << notice << status;
        }
        phase = Idle;
        if (applicationRunning && !suspendedDevice.isEmpty()) {
            const auto resume = suspendedDevice;
            suspendedDevice.clear();
            start(resume);
        } else emit changed();
    });
}

Digimon::~Digimon()
{
    stop();
    if (process.state() != QProcess::NotRunning && !process.waitForFinished(ShutdownTimeoutMs)) {
        process.kill();
        process.waitForFinished(1000);
    }
}

QVariantList Digimon::models() const
{
    QVariantList list;
    for (int i = 0; i < indexOf("connectionv3"); ++i)
        list.append(QVariantMap{{"id", ids[i]}, {"name", names[i]}});
    return list;
}

QVariantList Digimon::classicTamaModels() const
{
    QVariantList list;
    for (int i = indexOf("tama"); i < int(sizeof(ids) / sizeof(ids[0])); ++i)
        list.append(QVariantMap{{"id", ids[i]}, {"name", names[i]}});
    return list;
}

bool Digimon::isClassicTama() const
{
    return indexOf(id) >= indexOf("tama");
}

bool Digimon::isClassicDigimon() const
{
    const int model = indexOf(id);
    return model >= 0 && model < indexOf("digicolr");
}

QString Digimon::romPath(const QString &name) const
{
    return root + "/roms/" + name + (name == "connectionv3" ? ".bin" : ".zip");
}

bool Digimon::hasFirmware(const QString &name) const
{
    return indexOf(name) >= 0 && QFileInfo::exists(romPath(name));
}

bool Digimon::resetState(const QString &name)
{
    if ((busy() && id == name) || !hasFirmware(name)) return false;
    const auto directory = root + "/" + name;
    if (name == "connectionv3") {
        const auto state = directory + "/connection.sta";
        if (QFileInfo::exists(state) && !QFile::remove(state)) {
            notice = tr("Could not reset the Connection save.");
            emit changed();
            return false;
        }
    }
    if (name != "digicolr" && name != "connectionv3") {
        const auto state = directory + "/p1.tamasave";
        if (QFileInfo::exists(state) && !QFile::remove(state)) {
            notice = tr("Could not reset the device save.");
            emit changed();
            return false;
        }
    }
    for (const auto &data : {QStringLiteral("sta"), QStringLiteral("nvram")}) {
        QDir folder(root + "/" + name + "/" + data);
        if (folder.exists() && !folder.removeRecursively()) {
            notice = tr("Could not reset the device save.");
            emit changed();
            return false;
        }
    }
    QFile::remove(directory + "/preview.png");
    return true;
}

bool Digimon::erase(const QString &name)
{
    if ((busy() && id == name) || !hasFirmware(name)) return false;
    QDir folder(root + "/" + name);
    if ((folder.exists() && !folder.removeRecursively()) || !QFile::remove(romPath(name))) {
        notice = tr("Could not completely erase the device.");
        emit changed();
        return false;
    }
    if (suspendedDevice == name) suspendedDevice.clear();
    emit changed();
    return true;
}

void Digimon::savePreview() const
{
    if (running() && catchUpSeconds == 0)
        Storage::writePreview(root + "/" + id + "/preview.png", image());
}

void Digimon::togglePause()
{
    if (!running() || catchUpSeconds > 0) return;
    if (isConnection() || usesEpsonCore()) {
        paused = !paused;
        if (paused) {
            inputState = '0';
            if (usesEpsonCore()) p1_keys(0);
            connectionTimer.stop();
            audioPcm.clear();
        } else {
            connectionTimeMs = connectionClock.elapsed();
            connectionTimer.start();
        }
    } else {
        const auto path = root + "/" + id + "/pause-request";
        if (paused) {
            if (QFileInfo::exists(path) && !QFile::remove(path)) return;
        } else {
            buttons(0);
            QSaveFile request(path);
            if (!request.open(QIODevice::WriteOnly) || !request.commit()) return;
            audioPcm.clear();
        }
        paused = !paused;
    }
    emit changed();
}

void Digimon::save()
{
    if (!running()) return;
    if (usesEpsonCore()) { saveP1(); return; }
    if (isConnection()) { saveConnection(); return; }
    QSaveFile request(root + "/" + id + "/save-request");
    if (!request.open(QIODevice::WriteOnly) || !request.commit()) {
        notice = tr("Could not request a device save.");
        emit changed();
    }
}

void Digimon::setApplicationRunning(bool running)
{
    if (applicationRunning == running) return;
    applicationRunning = running;
    if (!running && (phase == Playing || phase == Booting)) {
        suspendedDevice = id;
        stop();
    } else if (running && phase == Idle && !suspendedDevice.isEmpty()) {
        const auto resume = suspendedDevice;
        suspendedDevice.clear();
        start(resume);
    }
}

void Digimon::start(const QString &name, const QString &file)
{
    const int model = indexOf(name);
    if (busy() || model < 0) return;
    if (name == "digicolr" && !QFileInfo(engine).isExecutable()) {
        fail(tr("The native LCD emulator core is missing."));
        return;
    }
    if (!QDir().mkpath(root + "/roms") || !QDir().mkpath(root + "/" + name)) {
        fail(tr("Could not create the device data folder."));
        return;
    }
    id = name;
    title = QLatin1String(names[model]);
    catchUpSeconds = 0;
    notice.clear();
    if (usesEpsonCore()) { startP1(file); return; }
    if (isConnection()) { startConnection(file); return; }
    process.setWorkingDirectory(root + "/" + name);
    checkingPath = romPath(name);
    if (!file.isEmpty()) {
        incoming.reset(new QTemporaryDir(root + "/import-XXXXXX"));
        checkingPath = incoming->path() + "/" + name + ".zip";
        if (!incoming->isValid() || !copyFile(file, checkingPath)) {
            fail(tr("Could not read the firmware archive."));
            return;
        }
        if (name == "digicolr" && isEnglishColorArchive(checkingPath)) {
            if (!copyFile(checkingPath, romPath(name))) {
                fail(tr("Could not store the firmware."));
                return;
            }
            incoming.reset();
            launch();
            return;
        }
    } else if (!hasFirmware(name)) {
        fail(tr("Select a matching ROM archive first."));
        return;
    } else {
        launch();
        return;
    }
    phase = Checking;
    watchdog.start(StartupTimeoutMs);
    process.start(engine, {"-noreadconfig", "-verifyroms", name, "-rompath", QFileInfo(checkingPath).absolutePath()});
    emit changed();
}

void Digimon::launch(bool allowSleepReplay)
{
    retrySleepReplay = false;
    const bool color = id == "digicolr";
    const QString directory = root + "/" + id;
    canKeepDisplayOn = color && isEnglishColorArchive(romPath(id));
    QFile::remove(directory + "/save-request");
    QFile::remove(directory + "/pause-request");
    QFile script(color ? ":/digimon/color.lua" : ":/digimon/classic.lua");
    QFile catchup(":/digimon/catchup.lua");
    QFile englishPatch(":/digimon/classic-english.lua");
    const bool translateClassic = !color && !isClassicTama();
    QSaveFile target(directory + "/host.lua");
    QFile input(directory + "/buttons");
    const char initialInput[] = {'0', canKeepDisplayOn && keepDisplayOn ? '1' : '0'};
    const int initialSize = color ? 2 : 1;
    if (!script.open(QIODevice::ReadOnly) || !catchup.open(QIODevice::ReadOnly) ||
        !target.open(QIODevice::WriteOnly) || target.write(catchup.readAll()) <= 0 ||
        (translateClassic && (!englishPatch.open(QIODevice::ReadOnly) ||
                              target.write(englishPatch.readAll()) <= 0)) ||
        target.write(script.readAll()) <= 0 || !target.commit() ||
        !input.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        input.write(initialInput, initialSize) != initialSize || !input.flush()) {
        fail(tr("Could not prepare the device session."));
        return;
    }
    input.close();
    inputState = '0';
    prepareAudio();
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("DMC_ASYNC_INPUT", "1");
    const QDir saves(directory + "/sta/" + id);
    QString slot = "auto";
    qint64 timestamp = QFileInfo(saves.filePath("auto.sta")).lastModified().toMSecsSinceEpoch();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        for (const QString &file : saves.entryList({"pending-replay-*.sta"}, QDir::Files))
            QFile::remove(saves.filePath(file));
        for (const QString &file : saves.entryList({"replay-*.sta"}, QDir::Files)) {
            bool valid = false;
            const qint64 checkpoint = file.mid(7, file.size() - 11).toLongLong(&valid);
            if (valid && checkpoint > timestamp && checkpoint <= now && QFileInfo(saves.filePath(file)).size() > 32) {
                timestamp = checkpoint;
                slot = QFileInfo(file).completeBaseName();
            }
        }
    }
    const double debt = Storage::applicationDebt(now, timestamp);
    environment.insert("DMC_SAVE_SLOT", slot);
    environment.insert("DMC_REPLAY_START_MS", QString::number(timestamp));
    environment.insert("DMC_CATCHUP_SECONDS", QString::number(debt, 'f', 3));
    environment.remove("DMC_SLEEP_REPLAY");
    environment.remove("DMC_ALLOW_LCD_IDLE_PATCH");
    if (canKeepDisplayOn) environment.insert("DMC_ALLOW_LCD_IDLE_PATCH", "1");
    if (color) {
        bool sessionFilesCleared = true;
        for (const QString &extension : {QStringLiteral("ready"), QStringLiteral("plan"), QStringLiteral("ack")}) {
            const QString path = directory + "/dmc-replay-v1." + extension;
            if (QFile::exists(path) && !QFile::remove(path)) sessionFilesCleared = false;
        }
        if (allowSleepReplay && sessionFilesCleared && debt >= 120 && canKeepDisplayOn)
            environment.insert("DMC_SLEEP_REPLAY", "1");
    }
    if (color && debt > 0) environment.insert("TAMAEMU_TIMER_A_SPARSE", "1");
    environment.insert("DMC_LIVE_AUDIO_RATE", QString::number(audioRate));
    if (color) environment.insert("DMC_HOST_PWM", "1");
#ifdef TAMA_SAILFISH
    environment.insert("SDL_VIDEODRIVER", "dummy");
#endif
    process.setProcessEnvironment(environment);
    pending.clear();
    lcd = QImage();
    symbols = QImage();
    classicLcd = QImage();
    classicSegments.clear();
    phase = Booting;
    QStringList options{id, "-rompath", root + "/roms", "-noreadconfig", "-skip_gameinfo",
                        "-video", "none", "-sound", "none",
                        "-noautoframeskip", "-frameskip", "0", "-throttle", "-norefreshspeed",
                        "-autoboot_delay", "0", "-autoboot_script", "host.lua"};
    if (!color) options << "-noautosave" << "-snapsize" << "320x310"
                        << "-samplerate" << QString::number(audioRate);
    watchdog.start(StartupTimeoutMs);
    process.start(engine, options);
    if (color && audioSink) audioPump.start();
    emit frameChanged();
    emit changed();
}

void Digimon::receive()
{
    const QByteArray bytes = process.readAllStandardOutput();
    if (phase != Playing && phase != Booting) return;
    pending += bytes;
    int end;
    while ((end = pending.indexOf('\n')) >= 0) {
        const QByteArray line = pending.left(end).trimmed();
        pending.remove(0, end + 1);
        if (line == "DMC REPLAY RETRY" && id == "digicolr") {
            retrySleepReplay = process.processEnvironment().value("DMC_SLEEP_REPLAY") == "1";
            continue;
        }
        if (line.startsWith("DMC CATCHUP ")) {
            watchdog.start(FrameTimeoutMs);
            const int seconds = line.mid(12).toInt();
            if (seconds == 0 && monochrome() && audio) {
                // Re-arm a native output that had no PCM during the replay.
                audioPump.stop();
                audioPcm.clear();
                audioFilter.reset();
                audio->reset();
                audioSink = audio->start();
            }
            if (catchUpSeconds != seconds) {
                catchUpSeconds = seconds;
                emit changed();
            }
            continue;
        }
        if (line == DigimonLcd::Keep) {
            if (phase == Playing) watchdog.start(FrameTimeoutMs);
            continue;
        }
        if (line.startsWith("DMC BEEP ")) {
            beep(line.mid(9));
            continue;
        }
        if (line.startsWith("DMC PCM ")) {
            playClassicAudio(line.mid(8));
            continue;
        }
        if (id == "digicolr" && line.startsWith("DMC PWM ")) {
            bool ok = false;
            const int reload = line.mid(8).toInt(&ok);
            if (ok && reload >= 0 && reload < 65536) {
                renderColorAudio();
                const double frequency = reload ? 24000000.0 / (65536 - reload) : 0;
                colorAudioTone = frequency > 0 && frequency < audioRate / 2.0;
                if (colorAudioTone) colorAudioFrequency = frequency;
            }
            continue;
        }
        if (phase == Booting && monochrome() && line.startsWith("DMC SVG ")) {
            const auto svg = QByteArray::fromHex(line.mid(8));
            prepareClassicSymbols(svg);
            prepareClassicSegments(svg);
            if (symbols.isNull()) qWarning("Digimon: could not read LCD symbols");
            continue;
        }
        const bool snapshot = line.startsWith("DMC IMAGE ");
        const bool segments = monochrome() && line.startsWith("DMC SEGMENTS ");
        if (!segments && !snapshot && !line.startsWith(DigimonLcd::FramePrefix) &&
            !line.startsWith(DigimonLcd::RowsPrefix) && line != DigimonLcd::Black) continue;
        const bool valid = segments ? drawClassicSegments(line.mid(13)) :
                           snapshot ? decodeSnapshot(line, classicLcd, symbols) :
                           DigimonLcd::updateLcd(line, lcd);
        if (!valid) {
            fail(tr("The emulator core sent invalid LCD data."));
            return;
        }
        if (snapshot || segments) lcd = classicDisplay();
        watchdog.start(FrameTimeoutMs);
        ++frame;
        emit frameChanged();
        if (phase == Booting) {
            phase = Playing;
            emit changed();
            emit started();
        }
    }
    if (pending.size() > 1400000) fail(tr("The LCD data exceeds the size limit."));
}

QImage Digimon::image() const
{
    if (!lcdColor || lcd.isNull() || !(monochrome() || isConnection())) return lcd;
    QImage tinted = lcd;
    const auto &stops = LcdPalette[lcdColor];
    for (int y = 0; y < tinted.height(); ++y) {
        const QRgb ink = lcdInk(stops, y, tinted.height()) & 0x00ffffff;
        auto *pixels = reinterpret_cast<QRgb *>(tinted.scanLine(y));
        for (int x = 0; x < tinted.width(); ++x)
            pixels[x] = qPremultiply(ink | (pixels[x] & 0xff000000));
    }
    return tinted;
}

void Digimon::setLcdColor(int choice)
{
    const int color = choice >= 0 && choice < int(sizeof LcdPalette / sizeof *LcdPalette) ? choice : 0;
    if (lcdColor == color) return;
    lcdColor = color;
    if (running() && (monochrome() || isConnection())) {
        ++frame;
        emit frameChanged();
    }
}

void Digimon::prepareClassicSymbols(const QByteArray &svg)
{
    if (!isClassicTama()) {
        symbols = ::classicSymbols(svg, false);
        return;
    }
    const bool angel = id == "tamaang";
    const QImage sheet = angel ? QImage(QStringLiteral(":/connection/angel-icons.png")) : QImage();
    QVector<ClassicSegment *> icons;
    for (auto &segment : classicSegments) {
        if ((segment.segment == 8 && segment.common < 4) ||
            (segment.segment == 28 && segment.common >= 12))
            icons.append(&segment);
    }
    if (icons.size() != 8 || (angel && sheet.size() != QSize(256, 128))) {
        symbols = ::classicSymbols(svg, true);
        return;
    }
    const auto center = [](const ClassicSegment *segment) {
        return QRect(segment->origin, segment->mask.size()).center();
    };
    std::sort(icons.begin(), icons.end(), [&](const auto *a, const auto *b) {
        return center(a).y() < center(b).y();
    });
    const auto byColumn = [&](const auto *a, const auto *b) { return center(a).x() < center(b).x(); };
    std::sort(icons.begin(), icons.begin() + 4, byColumn);
    std::sort(icons.begin() + 4, icons.end(), byColumn);

    // Optical centers measured against the visible LCD aperture in the
    // Gen 1/2 reference photo, in the 320 x 310 LCD coordinate space.
    const QPoint referenceCenters[] = {
        {53, 38}, {124, 37}, {195, 38}, {266, 38},
        {54, 275}, {124, 276}, {195, 276}, {266, 277},
    };
    int lowerRowOffset = 0;
    if (!angel) {
        QRect matrix;
        for (auto &segment : classicSegments) {
            if (!icons.contains(&segment))
                matrix |= QRect(segment.origin, segment.mask.size());
        }
        // Match the nearest edges and move the lower row as a unit.
        QRect topRow, bottomRow;
        for (int i = 0; i < icons.size(); ++i) {
            QRect bounds(QPoint(), icons.at(i)->mask.size());
            bounds.moveCenter(referenceCenters[i]);
            if (i < 4) topRow |= bounds;
            else bottomRow |= bounds;
        }
        lowerRowOffset = matrix.bottom() + (matrix.top() - topRow.bottom()) - bottomRow.top();
    }

    symbols = QImage(320, 310, QImage::Format_ARGB32_Premultiplied);
    symbols.fill(Qt::transparent);
    QPainter display(&symbols);
    for (int i = 0; i < icons.size(); ++i) {
        auto &segment = *icons.at(i);
        if (!angel) {
            QRect area(QPoint(), segment.mask.size());
            area.moveCenter(referenceCenters[i] + QPoint(0, i < 4 ? 0 : lowerRowOffset));
            segment.origin = area.topLeft();
            display.drawImage(segment.origin, segment.mask);
            continue;
        }
        const QImage tile = sheet.copy((i % 4) * 64, (i / 4) * 64, 64, 64);
        QRect ink;
        for (int y = 0; y < tile.height(); ++y)
            for (int x = 0; x < tile.width(); ++x)
                if (qAlpha(tile.pixel(x, y))) ink |= QRect(x, y, 1, 1);

        if (!ink.isEmpty()) {
            const QPoint position = center(&segment);
            segment.mask = tile.copy(ink).scaled(44, 38, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                               .convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QPainter tint(&segment.mask);
            tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
            tint.fillRect(segment.mask.rect(), QColor("#252120"));
            tint.end();
            QRect area(QPoint(), segment.mask.size());
            area.moveCenter(position);
            segment.origin = area.topLeft();
        }
        display.drawImage(segment.origin, segment.mask);
    }
}

bool Digimon::prepareClassicSegments(const QByteArray &svg)
{
    QDomDocument document;
    if (!document.setContent(svg)) return false;
    QDomElement layer;
    for (auto node = document.documentElement().firstChildElement("g"); !node.isNull();
         node = node.nextSiblingElement("g")) {
        if (node.attribute("inkscape:label") == "segs") {
            layer = node;
            break;
        }
    }
    if (layer.isNull()) return false;
    QSvgRenderer renderer(svg);
    const QRectF view = renderer.viewBoxF();
    if (!renderer.isValid() || view.isEmpty()) return false;
    QVector<ClassicSegment> masks;
    QTransform viewport;
    viewport.scale(320.0 / view.width(), 310.0 / view.height());
    viewport.translate(-view.x(), -view.y());
    // Use the same document order as the Lua host for the numbered segments.
    for (auto node = layer.firstChildElement(); !node.isNull(); node = node.nextSiblingElement()) {
        const QString key = node.firstChildElement("title").text().trimmed();
        if (key.isEmpty()) continue;
        const auto id = node.attribute("id");
        if (id.isEmpty() || !renderer.elementExists(id)) return false;
        const QRectF placed = viewport.mapRect(
            renderer.transformForElement(id).mapRect(renderer.boundsOnElement(id)));
        const QRect area = placed.toAlignedRect().intersected(QRect(0, 0, 320, 310));
        QImage mask(area.size(), QImage::Format_ARGB32_Premultiplied);
        if (!mask.isNull()) {
            mask.fill(Qt::transparent);
            QPainter painter(&mask);
            painter.setRenderHint(QPainter::Antialiasing);
            renderer.render(&painter, id, placed.translated(-area.topLeft()));
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(mask.rect(), QColor("#252120"));
        }
        const auto separator = key.indexOf('.');
        const int common = separator > 0 ? key.left(separator).toInt() : -1;
        const int segment = separator > 0 ? key.mid(separator + 1).toInt() : -1;
        if (common < 0 || common > 15 || segment < 0 || segment > 50) return false;
        masks.append({area.topLeft(), mask, common, segment});
    }
    if (masks.size() != 520) return false;
    classicSegments = std::move(masks);
    return true;
}

bool Digimon::drawClassicSegments(const QByteArray &bits)
{
    if (classicSegments.isEmpty() || bits.size() != classicSegments.size()) return false;
    QImage image(320, 310, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    if (!symbols.isNull()) {
        painter.setOpacity(0.25);
        painter.drawImage(image.rect(), symbols);
        painter.setOpacity(1);
    }
    for (int i = 0; i < bits.size(); ++i) {
        if (bits.at(i) == '1') painter.drawImage(classicSegments.at(i).origin, classicSegments.at(i).mask);
        else if (bits.at(i) != '0') return false;
    }
    painter.end();
    classicLcd = std::move(image);
    return true;
}

QImage Digimon::classicDisplay() const
{
    if (!lcdShadow || classicLcd.isNull()) return classicLcd;
    QImage image = classicLcd;
    QPainter painter(&image);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    painter.setOpacity(0.17);
    painter.drawImage(QPoint(2, 2), classicLcd);
    painter.end();
    return image;
}

void Digimon::sendInput()
{
    // Update the input file in place because Windows readers can block renames.
    // Color sessions carry the LCD policy in a second byte.
    QFile file(root + "/" + id + "/buttons");
    const char packet[] = {inputState, canKeepDisplayOn && keepDisplayOn ? '1' : '0'};
    const int size = id == "digicolr" ? 2 : 1;
    if (!file.open(QIODevice::ReadWrite | QIODevice::Unbuffered) || file.write(packet, size) != size)
        inputRetry.start();
    else inputRetry.stop();
}

void Digimon::setKeepDisplayOn(bool enabled)
{
    if (keepDisplayOn == enabled) return;
    keepDisplayOn = enabled;
    if (canKeepDisplayOn && (phase == Booting || phase == Playing)) sendInput();
}

void Digimon::setVolume(int percent)
{
    const int level = qBound(0, percent, 100);
    if (soundLevel == level) return;
    soundLevel = level;
    if (audio) audio->setVolume(soundLevel / 100.0);
    emit volumeChanged();
}

void Digimon::playClassicAudio(const QByteArray &packet)
{
    if (paused || packet.isEmpty() || packet.size() > audioRate || packet.size() % 4) return;
    if (testToneQueued && !audioPcm.isEmpty()) return;
    testToneQueued = false;
    queueAudio(QByteArray::fromHex(packet), 150);
}

void Digimon::renderColorAudio()
{
    if (!audioSink || audio->state() == QAudio::StoppedState) {
        audioPump.stop();
        return;
    }
    const qint64 target = qint64(colorAudioClock.nsecsElapsed() * (audioRate / 1e9));
    const int count = int(qBound<qint64>(0, target - colorAudioSamples, audioRate / 10));
    colorAudioSamples = target;
    if (testToneQueued && !audioPcm.isEmpty()) return;
    testToneQueued = false;
    if (!count) return;
    QByteArray pcm(count * 2, '\0');
    auto *output = reinterpret_cast<uchar *>(pcm.data());
    const double targetGain = colorAudioTone && !paused ? 9000 : 0;
    const double smoothing = 1.0 - std::exp(-1.0 / (0.0015 * audioRate));
    const double step = colorAudioFrequency / audioRate;
    // The Gen 1 piezo is driven by a pulse. Its strongest measured
    // overtones are the third and fifth. Fade them out before Nyquist.
    const bool p1 = usesEpsonCore();
    const double third = p1 ? 0.30 * qBound(0.0, (0.5 - 3 * step) / 0.06, 1.0) : 0;
    const double fifth = p1 ? 0.15 * qBound(0.0, (0.5 - 5 * step) / 0.06, 1.0) : 0;
    for (int i = 0; i < count; ++i) {
        colorAudioGain += (targetGain - colorAudioGain) * smoothing;
        colorAudioPhase += step;
        if (colorAudioPhase >= 1) colorAudioPhase -= 1;
        const double phase = 6.283185307179586 * colorAudioPhase;
        double sample = std::sin(phase);
        if (p1) sample += third * std::sin(3 * phase) + fifth * std::sin(5 * phase);
        const auto value = qint16(colorAudioGain * sample);
        qToLittleEndian<qint16>(value, output + 2 * i);
    }
    queueAudio(pcm, 150);
}

void Digimon::setAudioSmoothing(bool enabled)
{
    if (audioSmoothing == enabled) return;
    audioSmoothing = enabled;
    audioFilter.reset();
}

void Digimon::prepareAudio()
{
    audio.reset();
    audioSink = nullptr;
    audioRate = 44100;
    audioChannels = 1;
    audioFilter.reset();
    colorAudioClock.start();
    colorAudioSamples = 0;
    colorAudioFrequency = colorAudioPhase = colorAudioGain = 0;
    colorAudioTone = false;
    testToneQueued = false;
    const auto device = QAudioDeviceInfo::defaultOutputDevice();
    if (!device.isNull()) {
        QAudioFormat format;
        format.setCodec("audio/pcm");
        format.setSampleSize(16);
        format.setSampleType(QAudioFormat::SignedInt);
        format.setByteOrder(QAudioFormat::LittleEndian);
        for (int rate : {44100, 48000, device.preferredFormat().sampleRate()}) {
            if (rate <= 0) continue;
            format.setSampleRate(rate);
            for (int channels : {1, 2}) {
                format.setChannelCount(channels);
                if (!device.isFormatSupported(format)) continue;
                audio.reset(new QAudioOutput(device, format));
                const int bufferMs = isConnection() ? (audioSmoothing ? 80 : 60) : 100;
                audio->setBufferSize(rate * channels * 2 * bufferMs / 1000);
                audio->setVolume(soundLevel / 100.0);
                audioSink = audio->start();
                if (audioSink && audio->error() == QAudio::NoError) {
                    audioRate = rate;
                    audioChannels = channels;
                    qInfo() << "Digimon audio:" << device.deviceName() << rate << "Hz," << channels << "channels";
                    return;
                }
            }
        }
    }
    audio.reset();
    audioSink = nullptr;
    qWarning("Digimon audio: could not open a Windows or Sailfish PCM output.");
}

void Digimon::queueAudio(const QByteArray &mono, int maximumMs)
{
    if (!audioSink || mono.isEmpty() || mono.size() % 2) return;
    QByteArray samples = mono;
    if (audioSmoothing && !testToneQueued) audioFilter.process(samples, audioRate);
    if (audioChannels == 1) audioPcm.append(samples);
    else {
        for (int i = 0; i < samples.size(); i += 2) {
            audioPcm.append(samples.constData() + i, 2);
            audioPcm.append(samples.constData() + i, 2);
        }
    }
    const int queueMs = audioSmoothing && !testToneQueued ? qMax(maximumMs, 120) : maximumMs;
    int maxQueued = (audioRate * queueMs / 1000) * audioChannels * 2;
#ifdef Q_OS_WIN
    maxQueued = qMax(maxQueued, audio->periodSize());
#endif
    if (audioPcm.size() > maxQueued) audioPcm.remove(0, audioPcm.size() - maxQueued);
    if (!audioPcm.isEmpty() && !audioPump.isActive()) audioPump.start();
}

void Digimon::pumpAudio()
{
    if (!audioSink || audio->state() == QAudio::StoppedState) {
        audioPump.stop();
        return;
    }
    if (audioPcm.isEmpty()) {
        if (id != "digicolr" || phase == Stopping) audioPump.stop();
        return;
    }
    const int frameBytes = audioChannels * 2;
    const int startupMs = isConnection() ? (audioSmoothing ? 40 : 24) : 60;
    if (!testToneQueued && audio->state() == QAudio::IdleState &&
        audioPcm.size() < audioRate * frameBytes * startupMs / 1000) return;
    int writable = qMin(audioPcm.size(), audio->bytesFree()) / frameBytes * frameBytes;
#ifdef Q_OS_WIN
    if (!testToneQueued) {
        // Sub-period writes consume an entire Windows wave buffer. Keep one
        // period in the queue before submitting to avoid gaps between blocks.
        const int period = qMax(frameBytes, audio->periodSize() / frameBytes * frameBytes);
        writable = writable / period * period;
    }
#endif
    if (writable > 0) {
        const qint64 count = audioSink->write(audioPcm.constData(), writable);
        if (count > 0) audioPcm.remove(0, int(count));
    }
}

void Digimon::testSound()
{
    if (!running()) return;
    if (!soundLevel)
        notice = tr("Unmute the device and raise Volume to test sound.");
    else if (!audioSink || audio->state() == QAudio::StoppedState)
        notice = tr("No usable audio output. Check the Windows or VM playback device.");
    else {
        notice = tr("Playing a test tone.");
        audioPcm.clear();
        testToneQueued = true;
        queueAudio(tonePcm(880, audioRate / 3), 350);
    }
    emit changed();
}

void Digimon::beep(const QByteArray &arguments)
{
    const auto values = arguments.split(' ');
    const int reload = values.value(0).toInt();
    const int duration = values.value(1).toInt();
    if (values.size() != 2 || reload < 1 || reload > 65535 || duration < 1 || duration > 1000000)
        return;
    const double frequency = 24000000.0 / (65536 - reload);
    const int samples = int(qint64(duration) * audioRate / 1000000);
    if (frequency >= audioRate / 2 || samples < 1) return;
    queueAudio(tonePcm(frequency, samples));
}

QByteArray Digimon::tonePcm(double frequency, int samples) const
{
    QByteArray pcm(samples * 2, '\0');
    for (int i = 0; i < samples; ++i) {
        const int envelope = qMin(qMin(i, samples - 1 - i), 48);
        const qint16 sample = qint16(9000 * std::sin(6.283185307179586 * frequency * i / audioRate) * envelope / 48);
        qToLittleEndian<qint16>(sample, reinterpret_cast<uchar *>(pcm.data() + 2 * i));
    }
    return pcm;
}

void Digimon::buttons(int mask)
{
    if (phase != Playing || paused || (usesEpsonCore() && catchUpSeconds > 0)) return;
    const char next = "0123456789abcdef"[mask & (id == "tamaang" ? 15 : 7)];
    if (inputState == next) return;
    inputState = next;
    if (usesEpsonCore()) {
        p1_keys(unsigned(mask) & (id == "tamaang" ? 15u : 7u));
        return;
    }
    if (!isConnection()) sendInput();
}

void Digimon::stop()
{
    if (phase == Idle || phase == Stopping) return;
    savePreview();
    QFile::remove(root + "/" + id + "/pause-request");
    paused = false;
    if (audio) audio->stop();
    if (isConnection() || usesEpsonCore()) {
        connectionTimer.stop();
        connectionPaintTimer.stop();
        if (usesEpsonCore()) saveP1();
        else saveConnection();
        audioPump.stop();
        audioPcm.clear();
        audioSink = nullptr;
        audio.reset();
        connectionRom.clear();
        phase = Idle;
        emit changed();
        return;
    }
    const bool graceful = phase == Playing || phase == Booting;
    phase = Stopping;
    watchdog.start(ShutdownTimeoutMs);
    emit changed();
    if (graceful) {
        inputState = 'q';
        sendInput();
    } else process.kill();
}

void Digimon::fail(const QString &message)
{
    notice = message;
    watchdog.stop();
    inputRetry.stop();
    incoming.reset();
    if (audio) audio->stop();
    phase = process.state() == QProcess::NotRunning ? Idle : Stopping;
    if (phase == Stopping) process.kill();
    emit changed();
}
