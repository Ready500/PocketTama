#include "worker.h"
#include "storage.h"
#include <QAudioDeviceInfo>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QFile>
#include <QTemporaryDir>
extern "C" {
#include "dlc.h"
}
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <time.h>

namespace {
constexpr double FrameTime = 1.0 / 60;
constexpr double CatchUpThreshold = 0.25;
// Yield back to the worker event loop between bounded catch-up batches.
constexpr int CatchUpIntervalMs = 0;
constexpr int CatchUpPaintIntervalMs = 100;
constexpr int CatchUpBatchFrames = 480;
constexpr qint64 CatchUpBudgetNs = 20'000'000;
constexpr int SampleRate = 44100;

constexpr int MaxSaveSize = 16 * 1024 * 1024;
constexpr const char *StateBuild = "sf-4cd580a-01";

qint64 bootMillis(const QElapsedTimer &fallback)
{
#ifdef CLOCK_BOOTTIME
    timespec stamp{};
    if (clock_gettime(CLOCK_BOOTTIME, &stamp) == 0)
        return stamp.tv_sec * qint64(1000) + stamp.tv_nsec / 1000000;
#endif
    return fallback.elapsed();
}
}

Worker::Worker(QObject *parent) : QObject(parent), timer(new QTimer(this)), audioTimer(new QTimer(this))
{
    timer->setTimerType(Qt::PreciseTimer);
    connect(timer, &QTimer::timeout, this, &Worker::advance);
    audioTimer->setTimerType(Qt::PreciseTimer);
    audioTimer->setInterval(4);
    connect(audioTimer, &QTimer::timeout, this, &Worker::renderAudio);
    time.start();
}

Worker::~Worker()
{
    if (session) tama_close(session.get());
}

void Worker::resetClock()
{
    previous = lastSave = bootMillis(time);
    lastPaint = previous - 1000;
}

void Worker::open(const QString &directory, const QString &model, bool fresh, bool compensate)
{
    const QByteArray rom = Storage::read(directory + "/rom.bin", PS_ROM_SIZE);
    const auto *device = device_find(model.toUtf8().constData());
    auto next = std::make_unique<TamaSession>();
    if (!tama_open(next.get(), device, reinterpret_cast<const uint8_t *>(rom.constData()), rom.size())) {
        emit openFailed();
        emit message(tr("Invalid firmware or device model."));
        return;
    }

    shutdown();
    catchUp = compensate;
    session = std::move(next);
    folder = directory;
    romId = QCryptographicHash::hash(rom, QCryptographicHash::Sha256);
    static const struct { const char *model; const char *sha256; } supportedIdlePatches[] = {
        {"ps", "2e61d0606de60108bd43a565daadd867684d587dbdcbca47b74c48dcbe3c4657"},
        {"id", "1f8202c77f952524fec841e978b142bcb6c627225b1e761f00058c2be6901d48"},
        {"id-melody", "1ffc2595d36e951ef9ff5e00fad75c12a76004d2bd41eb6f692123afebc86bb7"},
        {"idl", "40639648dafd133ed350635819d1bb724ddfde4bc076c81580180a42c17e4caf"},
        {"4u", "14e3dff9451889e0cccf677e7398e3ac2ed925dd7f772e7db589f6719a4a2393"},
        {"4u", "a9fa972ec0e481214902906b3b91ab5d56142329dae6961e919442be7f36162f"},
        {"4u-plain", "d24de38bac50a9818123a298816c54499d669c60e5c8205f2031a26bf89be192"},
        {"plus-color", "4a56271ae1e13e291b34306fb42d84904f89630266ff40ed8e05781d3f753200"},
        {"plus-color-hexa", "ff8a83406b853041682bbbb598e10247341d42a566604cb54b33891d502b7e6a"},
    };
    canKeepDisplayOn = std::any_of(std::begin(supportedIdlePatches), std::end(supportedIdlePatches),
        [&](const auto &patch) { return model == patch.model && romId == QByteArray::fromHex(patch.sha256); });
    writesBlocked = false;
    const QString path = folder + "/game.tamasave";
    const QByteArray current = Storage::read(path, MaxSaveSize);
    const QByteArray backup = Storage::read(path + ".bak", MaxSaveSize);
    const bool hasSave = QFileInfo::exists(path) || QFileInfo::exists(path + ".bak");
    if (!fresh && hasSave && !restore(*session, current, pending)) {
        if (restore(*session, backup, pending)) {
            writesBlocked = !Storage::write(path, backup);
            emit message(tr("Backup loaded. Autosave is disabled if the main save could not be restored."));
        } else {
            writesBlocked = true;
            emit message(tr("The save is corrupt or incompatible. Existing files were kept."));
        }
    }
    careIndex = session->core.tone_ev_w;
    firstCareTone = -1;
    lastCareCall = -10;
    lastFrame = {};
    shownDebt = -1;
    offlinePending = pending;
    resetClock();
    if (fresh) save(true);
    paint();
    resetAudio(true);
    updateTimer();
    emit sessionChanged(true, QString::fromUtf8(device->title), canKeepDisplayOn);
}

bool Worker::restore(TamaSession &target, const QByteArray &bytes, double &debt)
{
    QByteArray flash, state;
    qint64 utc = 0;
    double savedDebt = 0;
    if (!Storage::unpack(bytes, romId, target.core.dev.rom_size, flash, state, utc, savedDebt))
        return false;
    auto candidate = std::make_unique<TamaSession>();
    if (!tama_open(candidate.get(), &target.core.dev,
                   reinterpret_cast<const uint8_t *>(flash.constData()), flash.size()))
        return false;
    if (mem_read32(&candidate->core, candidate->core.dev.ttbr_reset) !=
        mem_read32(&target.core, target.core.dev.ttbr_reset) ||
        state_decode(&candidate->core, reinterpret_cast<const uint8_t *>(state.constData()),
                     state.size(), StateBuild, nullptr, 0) != STATE_LOADED ||
        !std::isfinite(candidate->core.emu_secs) || candidate->core.stopped) {
        tama_close(candidate.get());
        return false;
    }
    tama_close(&target);
    target = *candidate;
    target.deadline = target.core.emu_secs;
    periph_buttons(&target.core, 0);
    debt = catchUp ? Storage::applicationDebt(QDateTime::currentMSecsSinceEpoch(), utc, savedDebt) : 0;
    return true;
}

QByteArray Worker::stateBytes(const TamaSession &source, double debt) const
{
    if (source.core.stopped) return {};
    const auto &core = source.core;
    uint8_t *blob = nullptr;
    size_t size = 0;
    if (!state_encode(&core, StateBuild, &blob, &size, nullptr, 0)) return {};
    const QByteArray state(reinterpret_cast<const char *>(blob), int(size));
    std::free(blob);
    return Storage::snapshot(romId,
        QByteArray::fromRawData(reinterpret_cast<const char *>(core.rom), int(core.dev.rom_size)),
        state, QDateTime::currentMSecsSinceEpoch(), debt);
}

void Worker::save(bool report)
{
    if (!session || session->core.stopped) return;
    if (writesBlocked) {
        if (report) emit message(tr("Saving is disabled. Import a valid save first."));
        return;
    }
    const QString path = folder + "/game.tamasave";
    const QByteArray state = stateBytes(*session, pending);
    const QByteArray old = Storage::read(path, MaxSaveSize);
    if (state.isEmpty() || (QFileInfo::exists(path) &&
        (old.isEmpty() || !Storage::write(path + ".bak", old))) || !Storage::write(path, state)) {
        emit message(tr("Could not save the device."));
    } else if (report) {
        emit message(tr("Game saved."));
    }
    lastSave = bootMillis(time);
}

void Worker::exportTo(const QString &path)
{
    if (!session) return;
    const QByteArray bytes = stateBytes(*session, pending);
    if (bytes.isEmpty() || QFileInfo::exists(path) || !Storage::write(path, bytes))
        emit message(tr("Export failed. Choose a different filename."));
    else
        emit message(tr("Save exported."));
}

void Worker::importFrom(const QString &path)
{
    if (!session) return;
    const QByteArray bytes = Storage::read(path, MaxSaveSize);
    auto candidate = std::make_unique<TamaSession>();
    const Emu &e = session->core;
    double debt = 0;
    if (!tama_open(candidate.get(), &e.dev, e.rom, e.dev.rom_size) ||
        !restore(*candidate, bytes, debt)) {
        tama_close(candidate.get());
        emit message(tr("This save is incompatible with the firmware or emulator version."));
        return;
    }

    if (activateImported(std::move(candidate), bytes, debt)) emit message(tr("Save imported."));
}

bool Worker::activateImported(std::unique_ptr<TamaSession> candidate, const QByteArray &bytes, double debt)
{
    const QString destination = folder + "/game.tamasave";
    const auto old = Storage::read(destination, MaxSaveSize);
    const QString archive = destination + "." + QString::number(QDateTime::currentMSecsSinceEpoch()) + ".previous";
    if (bytes.isEmpty() || (QFileInfo::exists(destination) && (old.isEmpty() || !Storage::write(archive, old))) ||
        !Storage::write(destination, bytes)) {
        tama_close(candidate.get());
        emit message(tr("Could not import the save."));
        return false;
    }
    tama_close(session.get());
    session = std::move(candidate);
    pending = offlinePending = debt;
    careIndex = session->core.tone_ev_w;
    firstCareTone = -1;
    lastCareCall = -10;
    writesBlocked = false;
    resetClock();
    resetAudio(true);
    paint();
    updateTimer();
    return true;
}

void Worker::shutdown()
{
    timer->stop();
    resetAudio(false);
    if (session) {
        periph_buttons(&session->core, 0);
        save();
        tama_close(session.get());
        session.reset();
    }
    pending = offlinePending = 0;
    buttons = 0;
    paused = false;
}

void Worker::setButtons(int mask)
{
    buttons = mask & 7;
    if (session && foreground() && !paused)
        periph_buttons(&session->core, uint8_t(buttons));
}

void Worker::setActive(bool visible)
{
    if (active == visible) return;
    accumulateTime(bootMillis(time));
    active = visible;
    if (!active) {
        buttons = 0;
        if (session) periph_buttons(&session->core, 0);
        save();
    } else if (session) {
        paint();
    }
    audioUnavailable = false;
    updateTimer();
    resetAudio(foreground());
}

void Worker::setDisplayOn(bool on)
{
    if (displayOn == on) return;
    accumulateTime(bootMillis(time));
    displayOn = on;
    if (!on) {
        buttons = 0;
        if (session) periph_buttons(&session->core, 0);
        save();
    } else if (session) {
        paint();
    }
    updateTimer();
    resetAudio(on);
}

void Worker::setPaused(bool value)
{
    paused = value;
    if (paused) {
        buttons = 0;
        if (session) periph_buttons(&session->core, 0);
        save();
    }
    previous = bootMillis(time);
    resetAudio(!paused);
    updateTimer();
}

void Worker::setAgeSpeed(int multiplier)
{
    switch (multiplier) {
    case 2: case 4: case 10: case 30: ageSpeed = multiplier; break;
    default: ageSpeed = 1; break;
    }
}

void Worker::setOptions(bool runBackground, bool compensate, bool autoSave, int level, bool smoothing, bool keepDisplay)
{
    accumulateTime(bootMillis(time));
    background = runBackground;
    catchUp = compensate;
    autosave = autoSave;
    if (!catchUp) {
        offlinePending = 0;
        pending = std::min(pending, FrameTime);
    }
    updateTimer();
    const bool restart = audioSmoothing != smoothing || (volume == 0) != (level == 0);
    volume = level;
    audioSmoothing = smoothing;
    keepDisplayOn = keepDisplay;
    if (restart) { audioUnavailable = false; resetAudio(true); }
    if (audio) audio->setVolume(volume / 100.0);
}

void Worker::updateTimer()
{
    if (!session || paused || session->core.stopped) {
        timer->stop();
        return;
    }
    const bool running = foreground() || background;
    const int delay = running && offlinePending > CatchUpThreshold ? CatchUpIntervalMs :
                      foreground() ? 8 : background ? 16 : 250;
    if (!timer->isActive() || timer->interval() != delay) timer->start(delay);
}

void Worker::accumulateTime(qint64 now)
{
    const double elapsed = std::max<qint64>(0, now - previous) / 1000.0;
    previous = now;
    if (!session || paused) return;
    const bool running = foreground() || background;
    if (running)
        pending = std::min(Storage::MaxPending, pending + (catchUp ? elapsed : std::min(elapsed, 0.1)));
    // Delayed foreground ticks still belong to live play. Replaying those ticks
    // with the offline core would suppress input and audio during a minigame.
    if (catchUp && running && !foreground() && elapsed > CatchUpThreshold)
        offlinePending = std::min(pending, offlinePending + elapsed);
}

void Worker::advance()
{
    const qint64 now = bootMillis(time);
    accumulateTime(now);
    if (!session || paused || (!foreground() && !background)) return;

    const bool catching = offlinePending > CatchUpThreshold;
    // Scale only the RTC. Offline replay always consumes real elapsed app time.
    session->core.rtc_mult = catching ? 1 : ageSpeed;
    session->core.no_sleep = canKeepDisplayOn && keepDisplayOn && foreground() && !catching;
    if (catching && audio) resetAudio(false);
    if (!catching && !audio && !audioUnavailable && foreground() && volume) resetAudio(true);
    const int limit = catching ? CatchUpBatchFrames : 16;
    const qint64 budget = catching ? CatchUpBudgetNs : 8'000'000;
    const qint64 start = time.nsecsElapsed();
    for (int i = 0; i < limit && pending >= FrameTime;) {
        const int frames = catching ? std::min(6, int(offlinePending / FrameTime)) : 1;
        const bool stepped = catching ? tama_catchup_frames(session.get(), unsigned(frames)) :
                             tama_frame(session.get(), uint8_t(foreground() ? buttons : 0));
        if (!stepped) {
            timer->stop();
            resetAudio(false);
            emit message(tr("Emulation stopped (PC %1). Check the firmware and device model.")
                             .arg(session->core.pc, 8, 16, QChar('0')));
            return;
        }
        pending -= frames * FrameTime;
        offlinePending = std::max(0.0, offlinePending - frames * FrameTime);
        i += frames;
        checkCareCall();
        if ((catching && offlinePending <= CatchUpThreshold) || time.nsecsElapsed() - start >= budget) break;
    }

    const int debt = offlinePending > CatchUpThreshold ? int(std::ceil(offlinePending)) : 0;
    const int paintInterval = foreground() ? (catching ? CatchUpPaintIntervalMs : 16) : 1000;
    if (displayOn && (now - lastPaint >= paintInterval || (shownDebt > 0 && debt == 0))) {
        if (!debt) paint();
        lastPaint = now;
        if (debt != shownDebt) {
            shownDebt = debt;
            emit catchUpChanged(debt);
        }
    }
    updateTimer();
    if (autosave && now - lastSave >= 30000) save();
}

void Worker::paint()
{
    alignas(uint32_t) uint32_t pixels[PANEL_W * PANEL_H];
    int w = 0, h = 0;
    lcd_render(&session->core, pixels, &w, &h);
    const QImage frame(reinterpret_cast<const uchar *>(pixels), w, h,
                       PANEL_W * sizeof(uint32_t), QImage::Format_RGB32);
    if (frame != lastFrame) {
        lastFrame = frame.copy();
        emit frameReady(lastFrame);
    }
}

void Worker::resetAudio(bool start)
{
    audioTimer->stop();
    if (audio) audio->stop();
    audio.reset();
    sink = nullptr;
    queuedAudio.clear();
    audioFilter.reset();
    if (!start || !foreground() || paused || !session || volume == 0 || offlinePending > CatchUpThreshold) return;
    QAudioFormat format;
    format.setCodec("audio/pcm");
    format.setChannelCount(1);
    format.setSampleRate(SampleRate);
    format.setSampleSize(16);
    format.setByteOrder(QAudioFormat::LittleEndian);
    format.setSampleType(QAudioFormat::SignedInt);
    const auto device = QAudioDeviceInfo::defaultOutputDevice();
    if (!device.isFormatSupported(format)) {
        audioUnavailable = true;
        emit message(tr("The audio device does not support the required PCM format."));
        return;
    }
    audio.reset(new QAudioOutput(device, format));
    audio->setBufferSize(SampleRate * 2 * (audioSmoothing ? 80 : 60) / 1000);
    audio->setVolume(volume / 100.0);
    sink = audio->start();
    if (!sink) {
        audio.reset();
        audioUnavailable = true;
        return;
    }
    const auto &core = session->core;
    audioCycle = core.cycles;
    eventIndex = core.tone_ev_w;
    tone = core.tone_on;
    frequency = core.tone_freq;
    phase = fraction = 0;
    audioTimer->start();
}

void Worker::renderAudio()
{
    const auto &core = session->core;
    const double hz = core.cmu.mclk_hz > 0 ? core.cmu.mclk_hz : core.dev.osc3_hz;
    if (!sink || hz <= 0) return;
    if (core.tone_ev_w - eventIndex > TONE_EV_N || core.cycles - audioCycle > hz / 2) {
        audioCycle = core.cycles;
        eventIndex = core.tone_ev_w;
        tone = core.tone_on;
        frequency = core.tone_freq;
        queuedAudio.clear();
        audioFilter.reset();
        return;
    }
    QByteArray pcm;
    pcm.reserve(2048);
    const int freeBytes = audio->bytesFree() & ~1;
    while (audioCycle < core.cycles) {
        uint64_t next = core.cycles;
        if (eventIndex != core.tone_ev_w) {
            const auto &event = core.tone_ev[eventIndex % TONE_EV_N];
            if (event.cyc <= audioCycle) {
                tone = event.on;
                frequency = event.freq;
                ++eventIndex;
                continue;
            }
            next = std::min(next, event.cyc);
        }
        const double samples = (next - audioCycle) * SampleRate / hz + fraction;
        const int count = int(samples);
        fraction = samples - count;
        for (int i = 0; i < count; ++i) {
            qint16 sample = 0;
            if (tone && frequency >= 20 && frequency <= 20000) {
                phase += frequency / SampleRate;
                if (phase >= 1) phase -= 1;
                sample = phase < 0.5 ? 9000 : -9000;
            }
            pcm.append(char(quint16(sample) & 255));
            pcm.append(char(quint16(sample) >> 8));
        }
        audioCycle = next;
    }
    if (audioSmoothing) audioFilter.process(pcm, SampleRate);
    queuedAudio.append(pcm);
    constexpr int maxBytes = SampleRate * 2 * 120 / 1000;
    if (queuedAudio.size() > maxBytes) queuedAudio.remove(0, queuedAudio.size() - maxBytes);
    const int startupMs = audioSmoothing ? 40 : 30;
    if (audio->state() == QAudio::IdleState && queuedAudio.size() < SampleRate * 2 * startupMs / 1000) return;
    int writable = qMin(freeBytes, queuedAudio.size());
#ifdef Q_OS_WIN
    const int period = qMax(2, audio->periodSize() & ~1);
    writable = writable / period * period;
#endif
    if (writable > 0) {
        const qint64 written = sink->write(queuedAudio.constData(), writable);
        if (written > 0) queuedAudio.remove(0, int(written));
    }
}



void Worker::checkCareCall()
{
    const Emu &core = session->core;
    if (core.tone_ev_w - careIndex > TONE_EV_N) careIndex = core.tone_ev_w - TONE_EV_N;
    while (careIndex != core.tone_ev_w) {
        const auto &event = core.tone_ev[careIndex++ % TONE_EV_N];
        if (!event.on) continue;
        if (event.freq > 1330 && event.freq < 1460) {
            firstCareTone = core.emu_secs;
        } else if (firstCareTone >= 0 && core.emu_secs - firstCareTone < 0.5 &&
                   event.freq > 1120 && event.freq < 1230) {
            firstCareTone = -1;
            if (core.emu_secs - lastCareCall >= 2) {
                lastCareCall = core.emu_secs;
                if (!foreground() && pending < CatchUpThreshold) emit careCall();
            }
        }
    }
}


void Worker::installDlc(const QString &path)
{
    if (!session || session->core.stopped || writesBlocked) return;
    auto &e = session->core;
    const auto *device = dlc_device_find(e.dev.name);
    if (!device || !device->nkinds) {
        emit message(tr("DLC slots are unavailable for this model."));
        return;
    }
    const QByteArray old(reinterpret_cast<const char *>(e.rom), e.dev.rom_size);
    QTemporaryDir temp(folder + "/dlc-XXXXXX");
    const QString image = temp.path() + "/flash.bin";
    if (!temp.isValid() || !Storage::write(image, old)) {
        emit message(tr("Could not create the temporary flash image."));
        return;
    }
    const auto fileName = QFile::encodeName(path);
    const auto imageName = QFile::encodeName(image);
    const char *paths[] = {fileName.constData()};
    DlcResult result{};
    char why[DLC_ERR_MAX]{};
    const int rc = dlc_inject(device, imageName.constData(), paths, 1, 0, 0,
                              nullptr, 0, &result, why, sizeof why);
    if (rc != 0 || result.error[0]) {
        emit message(tr("Could not install DLC (%1).").arg(QString::fromUtf8(rc ? why : result.error)));
        return;
    }
    const QByteArray next = Storage::read(image, e.dev.rom_size);
    if (next.size() != old.size()) {
        emit message(tr("The updated DLC flash image is invalid."));
        return;
    }

    auto candidate = std::make_unique<TamaSession>();
    if (!tama_open(candidate.get(), &e.dev, reinterpret_cast<const uint8_t *>(next.constData()), next.size())) {
        emit message(tr("Could not load the updated DLC flash image."));
        return;
    }
    memcpy(candidate->core.a0ram, e.a0ram, A0RAM_MAX);
    memcpy(candidate->core.ivram, e.ivram, IVRAM_MAX);
    memcpy(candidate->core.dstram, e.dstram, DSTRAM_MAX);
    const auto snapshot = stateBytes(*candidate, pending);
    if (activateImported(std::move(candidate), snapshot, pending))
        emit message(tr("DLC installed. The firmware restarted."));
}


