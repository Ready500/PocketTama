#include "digimon.h"
#include "storage.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QPainter>
#include <array>
#include <QtEndian>
#include <cmath>

extern "C" {
#include "../vendor/connection-v3/v3cpu.h"
}
#include "../vendor/connection-v3/v3lcd.inc"

namespace {
constexpr int RomSize = 512 * 1024;
constexpr quint64 TicksPerMs = quint64(V3_CLOCK) * V3_TICKS / 1000;
constexpr int AudioSlicesPerMs = 8;
constexpr int AudioSlicesPerSecond = AudioSlicesPerMs * 1000;
constexpr double PiezoPitchRatio = 1.0594630943592953; // One semitone
const QByteArray EnglishRom = QByteArray::fromHex("0c11cf7c91d1c11d0afa9cab9b8c70f386fd1ad6");

constexpr int InkLevels = 255;
const QColor LcdInk("#252120");

std::array<QImage, 10> loadConnectionIcons()
{
    const QImage source(QStringLiteral(":/connection/icons.png"));
    std::array<QImage, 10> icons;
    for (int i = 0; i < int(icons.size()); ++i) {
        const int x = i % 5 * source.width() / 5;
        const int y = i / 5 * source.height() / 2;
        const int right = (i % 5 + 1) * source.width() / 5;
        const int bottom = (i / 5 + 1) * source.height() / 2;
        QImage mask(right - x, bottom - y, QImage::Format_ARGB32_Premultiplied);
        QRect bounds;
        for (int row = 0; row < mask.height(); ++row) {
            auto *line = reinterpret_cast<QRgb *>(mask.scanLine(row));
            for (int col = 0; col < mask.width(); ++col) {
                const int gray = qGray(source.pixel(x + col, y + row));
                const int alpha = qBound(0, (245 - gray) * InkLevels / 210, InkLevels);
                line[col] = qPremultiply(qRgba(LcdInk.red(), LcdInk.green(), LcdInk.blue(), alpha));
                if (alpha) bounds |= QRect(col, row, 1, 1);
            }
        }
        if (!bounds.isEmpty()) icons[i] = mask.copy(bounds);
    }
    return icons;
}

QImage connectionDisplay(bool shadow)
{
    constexpr int LcdSize = 468;
    constexpr int Columns = 32;
    constexpr int Rows = 30;
    constexpr int Pitch = 9;
    constexpr int DotSize = 8; // One texel between dots, close to the P1 LCD pitch.
    constexpr int MatrixLeft = (LcdSize - Columns * Pitch) / 2;
    constexpr int MatrixTop = (LcdSize - Rows * Pitch) / 2;
    int mode = 0;
    const auto *ram = v3_vram(&mode);
    QImage image(LcdSize, LcdSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QVector<QRect> dots;
    dots.reserve(Columns * Rows);
    for (int y = 0; y < Rows; ++y) {
        for (int x = 0; x < Columns; ++x) {
            const int dot = V3_LCD[y][x];
            if (mode == 2 || (mode == 1 && (ram[dot >> 3] & (1 << (dot & 7))))) {
                dots.append(QRect(MatrixLeft + x * Pitch + 1, MatrixTop + y * Pitch + 1,
                                  DotSize, DotSize));
            }
        }
    }
    if (shadow) {
        QColor shadowInk = LcdInk;
        shadowInk.setAlpha(44);
        for (const auto &dot : dots)
            painter.fillRect(dot.translated(3, 3), shadowInk);
    }
    for (const auto &dot : dots) painter.fillRect(dot, LcdInk);
    const int segments[][2] = {{0, 7}, {1, 0}, {1, 1}, {1, 2}, {1, 3},
                               {6, 3}, {6, 2}, {6, 1}, {6, 0}, {5, 7}};
    constexpr int IconColumns[] = {47, 141, 234, 327, 421};
    constexpr int IconRows[] = {40, 430};
    static const auto icons = loadConnectionIcons();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < int(icons.size()); ++i) {
        if (icons[i].isNull()) continue;
        const bool lit = mode == 2 || (mode == 1 && (ram[segments[i][0]] & (1 << segments[i][1])));
        const QSize iconSize = icons[i].size().scaled(44, 35, Qt::KeepAspectRatio);
        QRect target(QPoint(), iconSize);
        target.moveCenter(QPoint(IconColumns[i % 5], IconRows[i / 5]));
        if (shadow) {
            painter.setOpacity(lit ? 0.17 : 0.08);
            painter.drawImage(target.translated(3, 3), icons[i]);
        }
        painter.setOpacity(lit ? 1.0 : 0.35);
        painter.drawImage(target, icons[i]);
    }
    return image;
}
}

void Digimon::setLcdShadow(bool enabled)
{
    if (lcdShadow == enabled) return;
    lcdShadow = enabled;
    if (!running()) return;
    if (isConnection()) lcd = connectionDisplay(lcdShadow);
    else if (monochrome() && !classicLcd.isNull()) lcd = classicDisplay();
    else return;
    ++frame;
    emit frameChanged();
}

void Digimon::startConnection(const QString &file)
{
    const QString path = romPath(id);
    const QByteArray rom = Storage::read(file.isEmpty() ? path : file, RomSize);
    if (rom.size() != RomSize || QCryptographicHash::hash(rom, QCryptographicHash::Sha1) != EnglishRom) {
        fail(tr("Select the supported English Tamagotchi Connection V3 firmware (512 KB)."));
        return;
    }
    if (!file.isEmpty() && !Storage::write(path, rom)) {
        fail(tr("Could not store the Connection firmware."));
        return;
    }

    connectionRom = rom;
    v3_init(reinterpret_cast<const uint8_t *>(connectionRom.constData()), quint32(connectionRom.size()));
    const QString statePath = root + "/" + id + "/connection.sta";
    const auto state = Storage::read(statePath, v3_state_size());
    connectionSaveValid = !QFileInfo::exists(statePath) ||
        (state.size() == int(v3_state_size()) &&
         v3_state_load(reinterpret_cast<const uint8_t *>(state.constData()), quint32(state.size())));
    if (!connectionSaveValid) notice = tr("The Connection save could not be loaded and will be kept.");
    v3_set_keys(0);
    inputState = '0';
    connectionAudioRemainder = 0;
    connectionPhase = 0;
    connectionAmplitude = 0;
    connectionToneHz = 0;
    connectionTimeMs = 0;
    connectionDebtMs = connectionSaveValid && !state.isEmpty() ?
        qint64(Storage::applicationDebt(QDateTime::currentMSecsSinceEpoch(),
                                   QFileInfo(statePath).lastModified().toMSecsSinceEpoch()) * 1000) : 0;
    catchUpSeconds = int((connectionDebtMs + 999) / 1000);
    prepareAudio();
    lcd = connectionDisplay(lcdShadow);
    ++frame;
    phase = Playing;
    connectionClock.start();
    updateRunInterval();
    connectionTimer.start();
    connectionPaintTimer.start();
    emit frameChanged();
    emit changed();
    emit started();
}

void Digimon::advanceConnection()
{
    const qint64 now = connectionClock.elapsed();
    const qint64 elapsed = qMax<qint64>(0, now - connectionTimeMs);
    connectionTimeMs = now;
    if (connectionDebtMs > 0) {
        v3_set_keys(0);
        QElapsedTimer budget;
        budget.start();
        while (connectionDebtMs > 0 && budget.elapsed() < 8) {
            const qint64 batch = qMin<qint64>(connectionDebtMs, 8);
            v3_run(TicksPerMs * batch);
            connectionDebtMs -= batch;
        }
        const int seconds = int((connectionDebtMs + 999) / 1000);
        if (seconds != catchUpSeconds) {
            catchUpSeconds = seconds;
            emit changed();
        }
        if (!connectionDebtMs) {
            paintConnection();
            saveConnection();
        }
        return;
    }
    if (ageSpeed != 1) {
        v3_set_keys(unsigned(inputState - '0'));
        QElapsedTimer budget;
        budget.start();
        qint64 left = qMin<qint64>(elapsed, 50) * ageSpeed;
        while ((!ageSpeed || left > 0) && budget.elapsed() < 8) {
            const auto batch = ageSpeed ? qMin<qint64>(left, 8) : 8;
            v3_run(TicksPerMs * batch);
            left -= batch;
        }
        return;
    }
    int remaining = int(qMin<qint64>(elapsed, 50)) * AudioSlicesPerMs;
    QByteArray pcm;
    if (audioSink) pcm.reserve((remaining * audioRate / AudioSlicesPerSecond + 1) * 2);
    v3_set_keys(unsigned(inputState - '0'));
    const double attack = 1.0 - std::exp(-1.0 / (0.0007 * audioRate));
    const double release = 1.0 - std::exp(-1.0 / (0.0025 * audioRate));
    const double pitchSmoothing = 1.0 - std::exp(-1.0 / (0.0008 * audioRate));
    while (remaining > 0) {
        v3_run(TicksPerMs / AudioSlicesPerMs);
        --remaining;
        if (!audioSink) continue;
        const double hz = v3_tone_hz() * PiezoPitchRatio;
        const int total = audioRate + connectionAudioRemainder;
        const int count = total / AudioSlicesPerSecond;
        connectionAudioRemainder = total % AudioSlicesPerSecond;
        const int offset = pcm.size();
        pcm.resize(offset + count * 2);
        const double target = hz > 0 && hz < audioRate / 2 ? 8000 : 0;
        const double envelopeSmoothing = target > 0 ? attack : release;
        // Keep oscillator phase across notes. A short frequency ramp removes
        // the abrupt slope change while retaining the firmware's target pitch.
        if (target > 0 && connectionAmplitude <= 0.5) connectionToneHz = hz;
        const double targetHz = target > 0 ? hz : connectionToneHz;
        for (int i = 0; i < count; ++i) {
            connectionAmplitude += (target - connectionAmplitude) * envelopeSmoothing;
            connectionToneHz += (targetHz - connectionToneHz) * pitchSmoothing;
            if (connectionAmplitude > 0.5) {
                connectionPhase += connectionToneHz / audioRate;
                connectionPhase -= std::floor(connectionPhase);
            }
            const double phase = 6.283185307179586 * connectionPhase;
            // Keep the smoothed fundamental and add the piezo overtones.
            const double step = connectionToneHz / audioRate;
            const double third = 0.30 * qBound(0.0, (0.5 - 3 * step) / 0.06, 1.0);
            const double fifth = 0.15 * qBound(0.0, (0.5 - 5 * step) / 0.06, 1.0);
            const double harmonic = third * std::sin(3 * phase) + fifth * std::sin(5 * phase);
            const qint16 sample = qint16(connectionAmplitude * (std::sin(phase) + harmonic));
            qToLittleEndian<qint16>(sample, reinterpret_cast<uchar *>(pcm.data() + offset + i * 2));
        }
    }
    queueAudio(pcm, 120);
}

void Digimon::paintConnection()
{
    if (connectionDebtMs > 0) return;
    const auto image = connectionDisplay(lcdShadow);
    if (image != lcd) {
        lcd = image;
        ++frame;
        emit frameChanged();
    }
}

void Digimon::saveConnection()
{
    if (!connectionSaveValid || connectionDebtMs > 0) return;
    QByteArray state(int(v3_state_size()), '\0');
    v3_state_save(reinterpret_cast<uint8_t *>(state.data()));
    notice = Storage::write(root + "/" + id + "/connection.sta", state) ?
        tr("Connection game saved.") : tr("Could not save the Connection device.");
    emit changed();
}
