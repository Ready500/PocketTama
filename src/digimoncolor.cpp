#include "digimon.h"
#include "gpce4.h"
#include "storage.h"
#include "../vendor/miniz/miniz.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QtEndian>

namespace {
constexpr int ArchiveLimit = 32 * 1024 * 1024;
constexpr int StateLimit = 1024 * 1024;
constexpr int FramesPerSecond = 60;
constexpr int FrameUnits = 1000;

bool extractColorRom(const QByteArray &archive, std::vector<uint8_t> &rom, std::vector<uint8_t> &flash)
{
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archive.constData(), size_t(archive.size()), 0)) return false;
    const auto extract = [&](const char *name, std::vector<uint8_t> &bytes) {
        const int index = mz_zip_reader_locate_file(&zip, name, nullptr, 0);
        mz_zip_archive_file_stat stat{};
        return index >= 0 && mz_zip_reader_file_stat(&zip, unsigned(index), &stat) &&
               stat.m_uncomp_size == bytes.size() &&
               mz_zip_reader_extract_to_mem(&zip, unsigned(index), bytes.data(), bytes.size(), 0);
    };
    const bool valid = extract("internal_rom_221017a.bin", rom) && extract("dmc_v1_base.bin", flash);
    mz_zip_reader_end(&zip);
    return valid;
}
}

void Digimon::startColor(const QString &file)
{
    const auto archive = Storage::read(file.isEmpty() ? romPath(id) : file, ArchiveLimit);
    std::vector<uint8_t> rom(0x10000), flash(0x800000);
    if (!extractColorRom(archive, rom, flash)) {
        fail(tr("Select a Digital Monster Color Ver. 1 ZIP with the matching internal ROM and SPI flash."));
        return;
    }
    QCryptographicHash identity(QCryptographicHash::Sha256);
    identity.addData(reinterpret_cast<const char *>(rom.data()), int(rom.size()));
    identity.addData(reinterpret_cast<const char *>(flash.data()), int(flash.size()));
    colorRomId = identity.result();
    colorCore.reset(new Gpce4(std::move(rom), std::move(flash)));
    if (!colorCore->valid()) {
        fail(tr("The Digital Monster Color firmware is invalid."));
        return;
    }
    if (!file.isEmpty() && !Storage::write(romPath(id), archive)) {
        fail(tr("Could not store the firmware."));
        return;
    }

    colorTicks = colorSaveMs = colorAudioRemainder = 0;
    colorRevision = 0;
    colorInput.clear();
    colorSaveValid = true;
    const auto path = root + "/" + id + "/gpce4.tamasave";
    if (QFileInfo::exists(path)) {
        QByteArray flashState, state;
        qint64 stamp = 0;
        double pending = 0;
        // Old snapshots contain a wall-clock stamp and replay debt. Restore
        // only the machine state, including LCD, timer phase and CPU registers.
        if (!Storage::unpack(Storage::read(path, StateLimit), colorRomId, 0, flashState, state, stamp, pending) ||
            !colorCore->loadState({state.cbegin(), state.cend()})) {
            colorSaveValid = false;
            notice = tr("The native save does not match this firmware or could not be loaded. It will be preserved.");
        }
    }
    catchUpSeconds = 0;
    symbols = {};
    classicLcd = {};
    lcd = QImage(Gpce4::Side, Gpce4::Side, QImage::Format_RGB16);
    lcd.fill(Qt::black);
    ++frame;
    paused = false;
    canKeepDisplayOn = colorCore->supportsKeepDisplayOn();
    connectionTimeMs = 0;
    prepareAudio();
    phase = Playing;
    connectionClock.start();
    updateRunInterval();
    if (foreground) connectionTimer.start();
    paintColor();
    connectionPaintTimer.start();
    emit frameChanged();
    emit changed();
    emit started();
}

void Digimon::advanceColor()
{
    const auto now = connectionClock.elapsed();
    const auto elapsed = now - connectionTimeMs;
    connectionTimeMs = now;
    if (!foreground || paused) return;
    const bool unlimited = !ageSpeed;
    // Only schedule extra live frames when there is room to process them.
    // Do not turn an unattainable multiplier into hours of saved replay debt.
    const auto live = qBound<qint64>(0, elapsed, 100) * FramesPerSecond;
    const auto extra = ageSpeed > 1
        ? qMin<qint64>(live * (ageSpeed - 1), qMax<qint64>(0, 60 * FrameUnits - colorTicks - live))
        : 0;
    colorTicks = qMin<qint64>(colorTicks + (unlimited ? 0 : live + extra), 60 * FrameUnits);
    colorCore->setKeepDisplayOn(keepDisplayOn);
    QElapsedTimer budget;
    budget.start();
    while (unlimited || colorTicks >= FrameUnits) {
        Gpce4::AudioFrame samples;
        const bool output = ageSpeed == 1 && audioSink && soundLevel;
        const auto buttons = colorInput.sample();
        if (!colorCore->advanceFrame(uint8_t(buttons), output ? &samples : nullptr)) {
            fail(tr("The Digimon Color CPU stopped at %1.").arg(colorCore->instructionAddress(), 6, 16, QChar('0')));
            return;
        }
        if (!unlimited) colorTicks -= FrameUnits;
        if (output) {
            colorAudioRemainder += audioRate;
            const int count = int(colorAudioRemainder / FramesPerSecond);
            colorAudioRemainder %= FramesPerSecond;
            QByteArray pcm(count * 2, '\0');
            auto *out = reinterpret_cast<uchar *>(pcm.data());
            for (int i = 0; i < count; ++i)
                qToLittleEndian<qint16>(samples[size_t(i) * samples.size() / size_t(count)], out + 2 * i);
            queueAudio(pcm, 60);
        }
        if (budget.elapsed() >= 8) break;
    }
    if (now - colorSaveMs >= 30000) {
        colorSaveMs = now;
        saveColor();
    }
}

void Digimon::paintColor()
{
    if (catchUpSeconds || colorRevision == colorCore->displayRevision()) return;
    colorRevision = colorCore->displayRevision();
    const auto &pixels = colorCore->displayFrame();
    lcd = QImage(reinterpret_cast<const uchar *>(pixels.data()), Gpce4::Side, Gpce4::Side,
                 Gpce4::Side * int(sizeof(uint16_t)), QImage::Format_RGB16).copy();
    ++frame;
    emit frameChanged();
}

void Digimon::saveColor()
{
    if (!colorSaveValid) return;
    const auto state = colorCore->saveState();
    if (state.empty()) return;
    const auto bytes = Storage::snapshot(colorRomId, {},
        QByteArray(reinterpret_cast<const char *>(state.data()), int(state.size())),
        QDateTime::currentMSecsSinceEpoch(), 0.0);
    if (!Storage::write(root + "/" + id + "/gpce4.tamasave", bytes)) {
        notice = tr("Could not save Digimon Color.");
        emit changed();
    }
}
