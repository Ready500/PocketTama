#include "digimon.h"
#include "storage.h"
#include "p1core.h"
#include "gpce4.h"
extern "C" {
#include "../vendor/connection-v3/v3cpu.h"
}

#include <QDir>
#include <QDebug>
#include <QAudioOutput>
#include <QAudioDeviceInfo>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QDomDocument>
#include <QPainter>
#include <QSvgRenderer>
#include <QtEndian>
#include <cmath>
#include <algorithm>

namespace {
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


}

Digimon::Digimon(const QString &path) : root(path + "/digimon")
{
    audioPump.setTimerType(Qt::PreciseTimer);
    audioPump.setInterval(4);
    connect(&audioPump, &QTimer::timeout, this, [this] {
        if (usesEpsonCore() && running()) renderColorAudio();
        pumpAudio();
    });
    connectionTimer.setTimerType(Qt::PreciseTimer);
    connectionTimer.setInterval(4);
    connect(&connectionTimer, &QTimer::timeout, this, [this] {
        const bool replay = catchUpSeconds > 0;
        if (colorCore) {
            advanceColor();
            if (colorCore && foreground && !catchUpSeconds && ageSpeed == 1) paintColor();
        }
        else if (usesEpsonCore()) advanceP1();
        else advanceConnection();
        if (replay && !catchUpSeconds) connectionTimeMs = connectionClock.elapsed();
        updateRunInterval();
    });
    connectionPaintTimer.setTimerType(Qt::PreciseTimer);
    connectionPaintTimer.setInterval(16);
    connect(&connectionPaintTimer, &QTimer::timeout, this, [this] { if (colorCore) paintColor(); else if (usesEpsonCore()) paintP1(); else paintConnection(); });
}

void Digimon::updateRunInterval()
{
    // Zero-interval timers run the next bounded batch as soon as the GUI
    // event loop is free, while leaving menu and window events serviceable.
    const int interval = catchUpSeconds || !ageSpeed ? 0 : (isConnection() && foreground ? 2 : 4);
    if (connectionTimer.interval() != interval) connectionTimer.setInterval(interval);
}

Digimon::~Digimon() { stop(); }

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
    const auto state = directory + "/" + (name == "digicolr" ? "gpce4.tamasave" :
                                           name == "connectionv3" ? "connection.sta" : "p1.tamasave");
    if (QFileInfo::exists(state) && !QFile::remove(state)) {
        notice = tr("Could not reset the device save.");
        emit changed();
        return false;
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
    paused = !paused;
    if (paused) {
        inputState = '0';
        if (usesEpsonCore()) p1_keys(0);
        colorInput.clear();
        connectionTimer.stop();
        prepareAudio();
    } else {
        connectionTimeMs = connectionClock.elapsed();
        prepareAudio();
        if (audioSink && usesEpsonCore()) audioPump.start();
        if (!colorCore || foreground) connectionTimer.start();
    }
    emit changed();
}

void Digimon::save()
{
    if (!running()) return;
    if (colorCore) saveColor();
    else if (usesEpsonCore()) saveP1();
    else if (isConnection()) saveConnection();
}

void Digimon::setApplicationRunning(bool running)
{
    if (applicationRunning == running) return;
    applicationRunning = running;
    if (!running && this->running()) {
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
    if (!QDir().mkpath(root + "/roms") || !QDir().mkpath(root + "/" + name)) {
        fail(tr("Could not create the device data folder."));
        return;
    }
    id = name;
    canKeepDisplayOn = false;
    title = QLatin1String(names[model]);
    catchUpSeconds = 0;
    notice.clear();
    if (usesEpsonCore()) { startP1(file); return; }
    if (isConnection()) { startConnection(file); return; }
    startColor(file);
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
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        const auto transform = renderer.transformForElement(id);
#else
        const auto transform = renderer.matrixForElement(id);
#endif
        const QRectF placed = viewport.mapRect(transform.mapRect(renderer.boundsOnElement(id)));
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

void Digimon::setVolume(int percent)
{
    const int level = qBound(0, percent, 100);
    if (soundLevel == level) return;
    soundLevel = level;
    if (audio) audio->setVolume(soundLevel / 100.0);
    emit volumeChanged();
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
    if (!count) return;
    QByteArray pcm(count * 2, '\0');
    auto *output = reinterpret_cast<uchar *>(pcm.data());
    // At 7,500 peak the fundamental plus the third and fifth harmonics
    // give 5,594 RMS. A pure sine needs about 7,920 peak for the same level.
    const double targetGain = colorAudioTone && !paused ? (usesEpsonCore() ? 7500 : 7920) : 0;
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

void Digimon::setForeground(bool active)
{
    if (foreground == active) return;
    foreground = active;
    if (!running()) return;
    buttons(0);
    if (colorCore) {
        colorInput.clear();
        colorTicks = 0;
        connectionTimeMs = colorSaveMs = connectionClock.elapsed();
        if (!active) {
            connectionTimer.stop();
            connectionPaintTimer.stop();
            saveColor();
        } else {
            if (!paused) connectionTimer.start();
            connectionPaintTimer.start();
        }
    }
    prepareAudio();
    if (audioSink && usesEpsonCore()) audioPump.start();
    updateRunInterval();
}

void Digimon::prepareAudio()
{
    audioPump.stop();
    audioSink = nullptr;
    if (audio) audio->reset();
    audio.reset();
    audioPcm.clear();
    colorAudioRemainder = connectionAudioRemainder = 0;
    connectionPhase = connectionAmplitude = connectionToneHz = 0;
    audioRate = 44100;
    audioChannels = 1;
    audioFilter.reset();
    colorAudioClock.start();
    colorAudioSamples = 0;
    colorAudioFrequency = colorAudioPhase = colorAudioGain = 0;
    colorAudioTone = false;
    if (!foreground || paused) return;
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
                const int bufferMs = audioSmoothing ? 80 : (isConnection() ? 48 : 64);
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
    if (audioSmoothing) audioFilter.process(samples, audioRate);
    if (audioChannels == 1) audioPcm.append(samples);
    else {
        for (int i = 0; i < samples.size(); i += 2) {
            audioPcm.append(samples.constData() + i, 2);
            audioPcm.append(samples.constData() + i, 2);
        }
    }
    const int queueMs = audioSmoothing ? qMax(maximumMs, 120) : maximumMs;
    int maxQueued = (audioRate * queueMs / 1000) * audioChannels * 2;
#ifdef Q_OS_WIN
    maxQueued = qMax(maxQueued, audio->periodSize());
#endif
    if (audioPcm.size() > maxQueued) {
        const int frameBytes = 2 * audioChannels;
        const int excess = audioPcm.size() - maxQueued;
        audioPcm.remove(0, excess / frameBytes * frameBytes);
    }
    if (!audioPcm.isEmpty() && !audioPump.isActive()) audioPump.start();
}

void Digimon::pumpAudio()
{
    if (!audioSink || audio->state() == QAudio::StoppedState) {
        audioPump.stop();
        return;
    }
    if (audioPcm.isEmpty()) {
        if (!usesEpsonCore()) audioPump.stop();
        return;
    }
    const int frameBytes = audioChannels * 2;
    const int startupMs = audioSmoothing ? 40 : (isConnection() ? 20 : 32);
    if (audio->state() == QAudio::IdleState &&
        audioPcm.size() < audioRate * frameBytes * startupMs / 1000) return;
    int writable = qMin(audioPcm.size(), audio->bytesFree()) / frameBytes * frameBytes;
#ifdef Q_OS_WIN
    // Sub-period writes consume an entire Windows wave buffer. Keep one
    // period in the queue before submitting to avoid gaps between blocks.
    const int period = qMax(frameBytes, audio->periodSize() / frameBytes * frameBytes);
    writable = writable / period * period;
#endif
    if (writable > 0) {
        const qint64 count = audioSink->write(audioPcm.constData(), writable);
        if (count > 0) audioPcm.remove(0, int(count));
    }
}

void Digimon::buttons(int mask)
{
    if (!running() || paused || catchUpSeconds > 0) return;
    if (colorCore) {
        if (!foreground) return;
        colorInput.setMask(uint8_t(mask & 7));
        return;
    }
    const char next = "0123456789abcdef"[mask & (id == "tamaang" ? 15 : 7)];
    if (inputState == next) return;
    inputState = next;
    if (usesEpsonCore()) {
        p1_keys(unsigned(mask) & (id == "tamaang" ? 15u : 7u));
        return;
    }
}

void Digimon::hardwareReset()
{
    if (!running() || catchUpSeconds) return;
    const auto path = root + "/" + id + "/";
    // RAM-only pets can lose progress even on a genuine reset. Keep a
    // separate, loadable checkpoint before changing any CPU state.
    QByteArray snapshot;
    QString file;
    if (colorCore && colorSaveValid) {
        const auto data = colorCore->saveState();
        file = "gpce4.tamasave";
        snapshot = Storage::snapshot(colorRomId, {},
            QByteArray(reinterpret_cast<const char *>(data.data()), int(data.size())),
            QDateTime::currentMSecsSinceEpoch(), 0.0);
    } else if (usesEpsonCore() && p1SaveValid) {
        QByteArray data(int(p1_state_size()), '\0');
        p1_save(data.data());
        file = "p1.tamasave";
        snapshot = Storage::snapshot(p1RomId, {}, data, QDateTime::currentMSecsSinceEpoch(), 0.0);
    } else if (isConnection() && connectionSaveValid) {
        file = "connection.sta";
        snapshot.resize(int(v3_state_size()));
        v3_state_save(reinterpret_cast<uint8_t *>(snapshot.data()));
    }
    if (snapshot.isEmpty() || !Storage::write(path + file + ".pre-reset", snapshot)) {
        notice = tr("Cannot back up the state. Reset cancelled.");
        emit changed();
        return;
    }
    inputState = '0';
    colorInput.clear();
    if (colorCore) {
        colorCore = colorCore->powerCycle();
        colorRevision = 0;
        colorTicks = 0;
        lcd.fill(Qt::black);
    } else if (usesEpsonCore()) {
        p1_hardware_reset();
        paintP1();
    } else {
        v3_reset(); // Retains the EEPROM.
        paintConnection();
    }
    connectionTimeMs = colorSaveMs = connectionClock.elapsed();
    prepareAudio();
    if (audioSink && usesEpsonCore()) audioPump.start();
    ++frame;
    emit frameChanged();
    emit changed();
}

void Digimon::stop()
{
    if (!running()) return;
    savePreview();
    connectionTimer.stop();
    connectionPaintTimer.stop();
    save();
    paused = false;
    audioPump.stop();
    if (audio) audio->stop();
    audioPcm.clear();
    audioSink = nullptr;
    audio.reset();
    connectionRom.clear();
    colorCore.reset();
    colorInput.clear();
    catchUpSeconds = 0;
    phase = Idle;
    emit changed();
}

void Digimon::fail(const QString &message)
{
    notice = message;
    connectionTimer.stop();
    connectionPaintTimer.stop();
    audioPump.stop();
    if (audio) audio->stop();
    audioSink = nullptr;
    audio.reset();
    audioPcm.clear();
    colorCore.reset();
    catchUpSeconds = 0;
    phase = Idle;
    emit changed();
}
