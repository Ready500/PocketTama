#include "digimon.h"
#include "emulationspeed.h"
#include "p1core.h"
#include "storage.h"
#include "../vendor/miniz/miniz.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <algorithm>
#include <iterator>

namespace {
constexpr int ArchiveLimit = 1024 * 1024;
constexpr int ClockRate = 32768;

struct ClassicFirmware {
    const char *romName;
    int romSize;
    const char *romSha1;
    const char *artworkName;
    int artworkSize;
    const char *artworkSha1;
};

const ClassicFirmware profiles[] = {
    {"digimon.bin", 16384, "1dde9b0aa81c8f4a1e22d3a79d4743833fc6cba7",
     "digimon.svg", 158040, "e0bafc2c907dbe49e366ff76f2aef622e058f915"},
    {"digimonv2.bin", 16384, "ab860ca9f31f478532122cb9d20f59964a080a27",
     "digimon.svg", 158040, "e0bafc2c907dbe49e366ff76f2aef622e058f915"},
    {"digimonv3.bin", 16384, "0acd50e623e20d857e13bae150ac03405896cf2b",
     "digimon.svg", 158040, "e0bafc2c907dbe49e366ff76f2aef622e058f915"},
    {"tama.bin", 12288, "4b4979cf92dc9d2fb6d7295a38f209f3da144f72",
     "tama.svg", 139072, "ab49471db21a00a3b3a68da39c40da69da5d7e1b"},
    {"tamag2.bin", 12288, "09e5101b37636a314fc599d5d69b4846721b3c88",
     "tama.svg", 139072, "ab49471db21a00a3b3a68da39c40da69da5d7e1b"},
    {"tamaang.bin", 16384, "f5899bb7717756ac581451cf16cf97d909961c5c",
     "tamaang.svg", 139978, "b416275a12173316e053fa994c5fd68a4d5c1a5c"},
};

// The same LCD patterns as the former Lua presentation filter.
const QHash<QByteArray, QByteArray> DigimonStatus = {
    {"00000000122048007d7444001022f4003c445000520e500052149000", "Hungry"},
    {"00000000122048003d7444001022f4003c445000520e500052149000", "Hungry"},
    {"00000000108110023c811104088111c83e80911004a013884cd42544", "Strength"},
    {"000000002004400879244410211447205d12444041004e2041009510", "DP"},
    {"400391004040111c407391624044490240e041024550820438d30418", "WIN"},
};
const QByteArray DigimonFeed("000000009000f9f800209000201000201000f8e000080000141c21ebc041225ccd224941224841424842");
const QHash<char, QVector<int>> DigimonGlyphs = {
    {'D', {31,17,14}},
    {'E', {31,21,17}},
    {'F', {31,5,1}},
    {'G', {14,17,29}},
    {'H', {31,4,31}},
    {'I', {17,31,17}},
    {'N', {31,2,31}},
    {'O', {14,17,14}},
    {'P', {31,5,2}},
    {'R', {31,5,26}},
    {'S', {18,21,9}},
    {'T', {1,31,1}},
    {'U', {15,16,15}},
    {'W', {15,16,12,16,15}},
    {'g', {92, 84, 124}},
    {'h', {31, 4, 28}},
    {'n', {28, 4, 28}},
    {'e', {28, 20, 8}},
    {'r', {28, 4, 4}},
    {'t', {4, 30, 20}},
    {'u', {28, 16, 28}},
    {'y', {76, 80, 60}},
};
constexpr int DigimonColumns[] = {
    20,21,22,23,24,25,26,27,29,30,31,32,33,34,35,36,
    19,18,17,16,15,14,13,12,8,7,6,5,4,3,2,1
};

void translateDigimon(QByteArray &bits, const QVector<int> &indexes)
{
    const auto at = [&](int x, int y) { return indexes[(15 - y) * 51 + DigimonColumns[x]]; };
    const auto signature = [&](int top, int left) {
        QByteArray key;
        for (int y = top; y < top + 7; ++y) {
            quint32 row = 0;
            for (int x = left; x < 32; ++x) row = (row << 1) | (bits.at(at(x, y)) == '1');
            key += QByteArray::number(row, 16).rightJustified((32 - left) / 4, '0');
        }
        return key;
    };
    const auto replace = [&](int top, int left, const QByteArray &label, int rows) {
        for (int y = top; y < top + rows; ++y)
            for (int x = left; x < 32; ++x) bits[at(x, y)] = '0';
        if (label == "WIN") left = (32 - 13) / 2;
        for (char letter : label) {
            const auto columns = label == "PROTEIN" && letter == 'I' ? QVector<int>{31} :
                                 DigimonGlyphs.value(letter);
            for (int column : columns) {
                for (int y = 0; y < 7; ++y)
                    if (column & (1 << y)) bits[at(left, top + y + 1)] = '1';
                ++left;
            }
            ++left;
        }
    };
    const auto status = DigimonStatus.value(signature(0, 0));
    if (!status.isEmpty()) replace(0, 0, status, 8);
    else if (signature(0, 8) + signature(8, 8) == DigimonFeed) {
        replace(0, 8, "FOOD", 8);
        replace(8, 7, "PROTEIN", 8);
    }
}

bool extractP1(const QByteArray &archive, const ClassicFirmware &profile, QByteArray &rom, QByteArray &artwork)
{
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, archive.constData(), size_t(archive.size()), 0)) return false;
    rom.resize(profile.romSize);
    artwork.resize(profile.artworkSize);
    const bool extracted =
        mz_zip_reader_extract_file_to_mem(&zip, profile.romName, rom.data(), profile.romSize, 0) &&
        mz_zip_reader_extract_file_to_mem(&zip, profile.artworkName, artwork.data(), profile.artworkSize, 0);
    mz_zip_reader_end(&zip);
    return extracted && QCryptographicHash::hash(rom, QCryptographicHash::Sha1) == QByteArray::fromHex(profile.romSha1) &&
           QCryptographicHash::hash(artwork, QCryptographicHash::Sha1) == QByteArray::fromHex(profile.artworkSha1);
}
}

void Digimon::startP1(const QString &file)
{
    const auto path = romPath(id);
    const auto archive = Storage::read(file.isEmpty() ? path : file, ArchiveLimit);
    QByteArray rom, artwork;
    const auto romName = (id + ".bin").toLatin1();
    const auto profileIt = std::find_if(std::begin(profiles), std::end(profiles),
                                      [&](const auto &entry) { return romName == entry.romName; });
    Q_ASSERT(profileIt != std::end(profiles));
    const auto &profile = *profileIt;
    if (!extractP1(archive, profile, rom, artwork)) {
        fail(tr("Select the matching ZIP for %1, including %2 and %3.")
             .arg(title, QString::fromLatin1(profile.romName), QString::fromLatin1(profile.artworkName)));
        return;
    }
    classicSegments.clear();
    if (!prepareClassicSegments(artwork)) {
        fail(tr("Could not load the device LCD artwork."));
        return;
    }
    if (!file.isEmpty() && !Storage::write(path, archive)) {
        fail(tr("Could not store the device firmware."));
        return;
    }
    prepareClassicSymbols(artwork);
    p1LcdIndexes.fill(-1, 16 * 51);
    for (int i = 0; i < classicSegments.size(); ++i) {
        const auto &segment = classicSegments[i];
        p1LcdIndexes[segment.common * 51 + segment.segment] = i;
    }
    if (isClassicDigimon()) {
        for (int y = 0; y < 16; ++y) {
            for (int column : DigimonColumns) {
                if (p1LcdIndexes[y * 51 + column] < 0) {
                    fail(tr("The Digimon LCD matrix is incomplete."));
                    return;
                }
            }
        }
    }
    p1_open(reinterpret_cast<const uint8_t *>(rom.constData()), size_t(rom.size()), isClassicDigimon());
    p1RomId = QCryptographicHash::hash(rom, QCryptographicHash::Sha256);
    const auto statePath = root + "/" + id + "/p1.tamasave";
    connectionDebtMs = 0;
    p1SaveValid = true;
    if (QFileInfo::exists(statePath)) {
        QByteArray flash, state;
        qint64 utc = 0;
        double pending = 0;
        const auto bytes = Storage::read(statePath, 8192);
        p1SaveValid = Storage::unpack(bytes, p1RomId, 0, flash, state, utc, pending) &&
                      size_t(state.size()) == p1_state_size() && p1_load(state.constData());
        if (p1SaveValid)
            connectionDebtMs = qint64(Storage::applicationDebt(QDateTime::currentMSecsSinceEpoch(), utc, pending) * 1000);
        else notice = tr("The device save could not be loaded and will be kept.");
    }
    catchUpSeconds = int((connectionDebtMs + 999) / 1000);
    p1_keys(0);
    canKeepDisplayOn = false;
    paused = false;
    inputState = '0';
    connectionTimeMs = p1TickFraction = 0;
    p1Frame.clear();
    prepareAudio();
    phase = Playing;
    connectionClock.start();
    updateRunInterval();
    connectionTimer.start();
    connectionPaintTimer.start();
    if (audioSink) audioPump.start();
    paintP1();
    emit changed();
    emit started();
}

void Digimon::setAgeSpeed(int multiplier)
{
    ageSpeed = emulationSpeed(multiplier);
    updateRunInterval();
}

void Digimon::advanceP1()
{
    const auto now = connectionClock.elapsed();
    const auto elapsed = now - connectionTimeMs;
    connectionTimeMs = now;
    const bool catchingUp = connectionDebtMs > 0;
    p1_set_age_speed(1);
    const bool unlimited = !catchingUp && !ageSpeed;
    if (!catchingUp) connectionDebtMs += elapsed * ageSpeed;
    QElapsedTimer budget;
    budget.start();
    do {
        const auto batch = unlimited ? 64 : qMin<qint64>(connectionDebtMs, 64);
        const auto clocks = batch * ClockRate + p1TickFraction;
        p1TickFraction = int(clocks % 1000);
        if (!p1_run(uint32_t(clocks / 1000))) {
            connectionTimer.stop();
            connectionPaintTimer.stop();
            audioPump.stop();
            fail(tr("The Epson CPU stopped."));
            return;
        }
        if (!unlimited) connectionDebtMs -= batch;
    } while ((unlimited || connectionDebtMs > 0) && budget.elapsed() < 5);

    const double tone = connectionDebtMs > 0 || ageSpeed != 1 ? 0 : p1_frequency();
    if (tone != (colorAudioTone ? colorAudioFrequency : 0)) {
        renderColorAudio();
        colorAudioTone = tone > 0;
        // Let the oscillator continue through its release instead of
        // freezing the last sample into a short DC pulse.
        if (tone > 0) colorAudioFrequency = tone;
    }
    const int remaining = int((connectionDebtMs + 999) / 1000);
    if ((catchingUp || catchUpSeconds > 0) && catchUpSeconds != remaining) {
        catchUpSeconds = remaining;
        emit changed();
    }
}

void Digimon::paintP1()
{
    if (connectionDebtMs > 0 && !p1Frame.isEmpty()) return;
    QByteArray bits;
    bits.reserve(classicSegments.size());
    for (const auto &segment : classicSegments)
        bits.append(p1_segment(segment.common, segment.segment) ? '1' : '0');
    if (bits == p1Frame) return;
    p1Frame = bits;
    if (isClassicDigimon() && (id != "digimon" || english)) translateDigimon(bits, p1LcdIndexes);
    if (!drawClassicSegments(bits)) return;
    lcd = classicDisplay();
    ++frame;
    emit frameChanged();
}

void Digimon::saveP1()
{
    if (!p1SaveValid) return;
    QByteArray state(int(p1_state_size()), '\0');
    p1_save(state.data());
    const auto path = root + "/" + id + "/p1.tamasave";
    const auto timestamp = QDateTime::currentMSecsSinceEpoch();
    const auto bytes = Storage::snapshot(p1RomId, {}, state, timestamp, connectionDebtMs / 1000.0);
    if (!Storage::write(path, bytes)) {
        notice = tr("Could not save the device Tamagotchi.");
        emit changed();
    }
}
