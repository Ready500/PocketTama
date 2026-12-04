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
        if (Storage::unpack(Storage::read(path, StateLimit), colorRomId, 0, flashState, state, stamp, pending) &&
            colorCore->loadState({state.cbegin(), state.cend()})) {
            colorTicks = qRound64(Storage::applicationDebt(QDateTime::currentMSecsSinceEpoch(), stamp, pending)
                                  * FramesPerSecond * FrameUnits);
        } else {
            colorSaveValid = false;
            notice = tr("The native save does not match this firmware or could not be loaded. It will be preserved.");
        }
    }
    catchUpSeconds = int((colorTicks + FramesPerSecond * FrameUnits - 1) / (FramesPerSecond * FrameUnits));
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
    connectionTimer.start();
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
    const bool catchingUp = catchUpSeconds > 0;
    colorTicks = qMin(colorTicks + elapsed * FramesPerSecond,
                      qint64(Storage::MaxPending * FramesPerSecond * FrameUnits));
    colorCore->setKeepDisplayOn(keepDisplayOn && !catchingUp);
    QElapsedTimer budget;
    budget.start();
    while (colorTicks >= FrameUnits) {
        Gpce4::AudioFrame samples;
        const bool output = !catchingUp && audioSink && soundLevel && !testToneQueued;
        const auto buttons = catchingUp ? 0 : colorInput.sample();
        if (!colorCore->advanceFrame(uint8_t(buttons), output ? &samples : nullptr, catchingUp)) {
            fail(tr("The Digimon Color CPU stopped at %1.").arg(colorCore->instructionAddress(), 6, 16, QChar('0')));
            return;
        }
        colorTicks -= FrameUnits;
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
    if (catchingUp) {
        const auto seconds = colorTicks < FrameUnits ? 0 :
            int((colorTicks + FramesPerSecond * FrameUnits - 1) / (FramesPerSecond * FrameUnits));
        if (catchUpSeconds != seconds) {
            catchUpSeconds = seconds;
            emit changed();
        }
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
        QDateTime::currentMSecsSinceEpoch(), double(colorTicks) / (FramesPerSecond * FrameUnits));
    if (!Storage::write(root + "/" + id + "/gpce4.tamasave", bytes)) {
        notice = tr("Could not save Digimon Color.");
        emit changed();
    }
}
