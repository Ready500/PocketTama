#include "controller.h"
#include "storage.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeySequence>
#include <QStandardPaths>
#include <QSemaphore>
#include <QUuid>
extern "C" {
#include "dlc.h"
}

namespace {
QVariantList defaultBindings()
{
    return {int(Qt::Key_1), int(Qt::Key_2), int(Qt::Key_3),
            int(Qt::Key_Asterisk), int(Qt::Key_NumberSign), int(Qt::Key_0), int(Qt::Key_F6),
#ifdef TAMA_SAILFISH
            int(Qt::Key_Back), int(Qt::Key_MenuKB)};
#else
            int(Qt::Key_F1), int(Qt::Key_F2)};
#endif
}
}

Controller::Controller(const QString &path, QObject *parent)
    : QObject(parent), root(path), settings(root + "/settings.ini", QSettings::IniFormat),
      worker(new Worker)
{
    preferences = {{"mode", 1}, {"touch", true}, {"label", true}, {"volume", 70},
                   {"mute", false}, {"background", false}, {"keepScreenOn", false},
                   {"pixSync", false}, {"forcedBackground", false},
                   {"autosave", true}, {"notify", false}, {"debug", false}, {"audioSmoothing", false}, {"keepDisplayOn", false},
                   {"digimonBackdrop", 0}, {"tamaConnectionBackdrop", 0}, {"tamaClassicBackdrop", -1}, {"backdropIntensity", 90}, {"lcdShadow", true}, {"lcdColor", 0},
                   {"mirrorSelfieCamera", true},
                   {"digimonEnglish", true}, {"speedFix", true}, {"fastForward", 1}, {"faceplate", QStringLiteral("4cdd847f_original")}, {"bindings", defaultBindings()}};
    for (auto it = preferences.begin(); it != preferences.end(); ++it)
        it.value() = settings.value(it.key() == "background" ? QStringLiteral("confirmedBackground") : it.key(), it.value());
    auto keys = preferences.value("bindings").toList();
    const auto defaults = defaultBindings();
    // INI lists may come back as strings. QML indexOf compares Qt key codes strictly.
    for (auto &key : keys) key = key.toInt();
    while (keys.size() < defaults.size()) {
        const auto key = defaults.at(keys.size());
        keys.append(keys.contains(key) ? QVariant(int(Qt::Key_unknown)) : key);
    }
#ifdef TAMA_SAILFISH
    // Older versions saved desktop shortcuts even on the phone.
    if (keys[7].toInt() == Qt::Key_Back && keys[8].toInt() == Qt::Key_Menu)
        keys[8] = int(Qt::Key_MenuKB);
    for (int i = 0; i < 7; ++i) {
        const int key = keys[i].toInt();
        if (key == Qt::Key_F1 || key == Qt::Key_F2) keys[i] = int(Qt::Key_unknown);
    }
    for (int i = 7; i <= 8; ++i) {
        if (keys[i].toInt() != Qt::Key_F1 && keys[i].toInt() != Qt::Key_F2) continue;
        const int other = i == 7 ? 8 : 7;
        keys[i] = keys[other] == defaults[i] ? defaults[other] : defaults[i];
    }
#endif
    preferences["bindings"] = keys;
    library = settings.value("profiles").toList();
    devicePreferences = settings.value("deviceOptions").toMap();
    lastPet = settings.value("lastPet", settings.value("current").toString().isEmpty()
                             ? QString() : "tama/" + settings.value("current").toString()).toString();
    worker->moveToThread(&thread);
    qRegisterMetaType<WorkerJob>("WorkerJob");
    connect(this, &Controller::workRequested, worker, [](const WorkerJob &job) { job(); },
            Qt::QueuedConnection);
    connect(worker, &Worker::openFailed, this, [this] { switching = false; applyOptions(); emit changed(); });
    connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(worker, &Worker::frameReady, this, [this](const QImage &image) {
        lcd = image;
        ++frame;
        emit frameChanged();
    });
    connect(worker, &Worker::message, this, &Controller::report);
    connect(worker, &Worker::sessionChanged, this, [this](bool ready, const QString &title, bool displayOverride) {
        switching = false;
        canKeepDisplayOn = ready && displayOverride;
        if (ready) {
            current = requested;
            settings.setValue("current", current);
            settings.sync();
            paused = false;
            backlog = 0;
            rememberPet("tama/" + current);
            applyOptions();
        }
        loaded = ready;
        model = title;
        emit changed();
        if (ready) emit sessionOpened();
    });
    connect(worker, &Worker::catchUpChanged, this, [this](int seconds) {
        backlog = seconds;
        emit changed();
    });
    connect(worker, &Worker::careCall, this, [this] {
        if (options().value("notify").toBool()) emit careRequested();
    });
    thread.start();
    applyOptions();
    if (lastPet.startsWith("tama/")) start(lastPet.mid(5));
}

Controller::~Controller()
{
    savePreview();
    stopWorker();
    thread.quit();
    thread.wait();
}

void Controller::stopWorker()
{
    QSemaphore stopped;
    dispatch([&stopped](Worker &w) { w.shutdown(); stopped.release(); });
    stopped.acquire();
}

QString Controller::home() const { return QDir::homePath(); }
QString Controller::documents() const
{
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}
QVariantList Controller::profiles() const { return library; }

QVariantList Controller::models() const
{
    QVariantList result{QVariantMap{{"id", QString()}, {"name", tr("Auto-detect")}}};
    for (size_t i = 0; const auto *p = device_at(i); ++i)
        result.append(QVariantMap{{"id", QString::fromUtf8(p->name)},
                                  {"name", QString::fromUtf8(p->title)}});
    return result;
}

void Controller::report(const QString &text)
{
    notice = text;
    emit changed();
}

void Controller::applyOptions()
{
    const auto values = options();
    const bool background = values.value("background").toBool();
    const bool autosave = values.value("autosave").toBool();
    const int volume = values.value("mute").toBool() ? 0 : values.value("volume").toInt();
    const bool smoothing = preferences.value("audioSmoothing").toBool();
    const bool keepDisplay = values.value("keepDisplayOn").toBool();
    const int speed = ageBoost ? 30 : values.value("fastForward").toInt();
    dispatch([=](Worker &w) {
        w.setOptions(background, true, autosave, volume, smoothing, keepDisplay);
        w.setAgeSpeed(speed);
    });
}

QVariantMap Controller::options() const
{
    return optionsFor(lastPet);
}

QVariantMap Controller::optionsFor(const QString &pet) const
{
    auto values = preferences;
    if (pet.startsWith("digimon/")) {
        values["touch"] = true;
        values["label"] = true;
    }
    const auto overrides = devicePreferences.value(pet).toMap();
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        if (it.key() != "audioSmoothing" && it.key() != "background" && it.key() != "keepScreenOn") values.insert(it.key(), it.value());
    values["globalFaceplate"] = preferences.value("faceplate");
    values["localArtwork"] = QFile::exists(QStringLiteral(":/tama/faceplates/4cdd847f_original.png"));
    values["deviceFaceplate"] = overrides.value("faceplate").toString();
    return values;
}

void Controller::deviceOption(const QString &key, const QVariant &value)
{
    if (lastPet.isEmpty() || key == "bindings" || key == "debug" || key == "audioSmoothing" ||
        !preferences.contains(key)) return;
    auto overrides = devicePreferences.value(lastPet).toMap();
    overrides[key] = value;
    devicePreferences[lastPet] = overrides;
    settings.setValue("deviceOptions", devicePreferences);
    settings.sync();
    applyOptions();
    emit changed();
}

void Controller::setAgeBoost(bool enabled)
{
    if (ageBoost == enabled) return;
    ageBoost = enabled;
    applyOptions();
}

void Controller::rememberPet(const QString &key)
{
    if (lastPet == key) return;
    lastPet = key;
    settings.setValue("lastPet", lastPet);
    settings.sync();
    emit changed();
}

void Controller::forgetPet(const QString &key)
{
    devicePreferences.remove(key);
    settings.setValue("deviceOptions", devicePreferences);
    if (lastPet == key) rememberPet({});
    settings.sync();
}

QUrl Controller::libraryPreview(const QString &key) const
{
    const auto id = key.section('/', 1);
    QString folder;
    if (key.startsWith("tama/") && !entry(id).isEmpty()) folder = root + "/" + id;
    else if (key.startsWith("digimon/") &&
             QStringList{"digimon", "digimonv2", "digimonv3", "digicolr", "connectionv3",
                         "tama", "tamag2", "tamaang"}.contains(id))
        folder = root + "/digimon/" + id;
    if (folder.isEmpty()) return {};
    const auto path = folder + "/preview.png";
    return Storage::previewUrl(path);
}

void Controller::savePreview() const
{
    if (loaded && !switching && backlog == 0 && !current.isEmpty())
        Storage::writePreview(root + "/" + current + "/preview.png", lcd);
}

void Controller::closeDevice()
{
    if (!loaded || switching) return;
    savePreview();
    stopWorker();
    loaded = paused = false;
    current.clear();
    model.clear();
    notice.clear();
    lcd = {};
    backlog = 0;
    ++frame;
    emit frameChanged();
    emit changed();
}

void Controller::hardwareReset()
{
    if (loaded && !switching) dispatch([](Worker &w) { w.hardwareReset(); });
}

void Controller::resetDevice()
{
    if (!loaded || switching) return;
    const auto device = entry(current).value("device").toString();
    if (device.isEmpty()) return;
    requested = current;
    switching = true;
    const QString directory = root + "/" + current;
    dispatch([=](Worker &w) { w.open(directory, device, true, true); });
    emit changed();
}

bool Controller::resetProfile(const QString &id)
{
    if (switching || entry(id).isEmpty()) return false;
    if (loaded && current == id) {
        resetDevice();
        return true;
    }
    const auto folder = root + "/" + id;
    for (const auto &name : {QStringLiteral("game.tamasave.bak"), QStringLiteral("game.tamasave"),
                             QStringLiteral("preview.png")}) {
        const auto path = folder + "/" + name;
        if (QFileInfo::exists(path) && !QFile::remove(path)) {
            report(tr("Could not reset the device save."));
            return false;
        }
    }
    return true;
}

void Controller::option(const QString &key, const QVariant &value)
{
    if (!preferences.contains(key)) return;
    preferences[key] = value;
    settings.setValue(key == "background" ? QStringLiteral("confirmedBackground") : key, value);
    settings.sync();
    applyOptions();
    emit changed();
}

QVariantMap Controller::entry(const QString &id) const
{
    for (const auto &item : library) {
        auto data = item.toMap();
        if (data.value("id") == id) return data;
    }
    return {};
}

bool Controller::storeProfiles(const QVariantList &list)
{
    settings.setValue("profiles", list);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        report(tr("Could not save the device library."));
        return false;
    }
    library = list;
    emit changed();
    return true;
}

void Controller::start(const QString &id)
{
    startProfile(id, false);
}

void Controller::startProfile(const QString &id, bool fresh)
{
    const auto data = entry(id);
    if (data.isEmpty() || switching || !QFileInfo::exists(root + "/" + id + "/rom.bin")) {
        if (!id.isEmpty()) report(tr("Could not open the device profile."));
        return;
    }
    savePreview();
    requested = id;
    switching = true;
    notice.clear();
    const QString directory = root + "/" + id;
    const QString device = data.value("device").toString();
    dispatch([=](Worker &w) { w.open(directory, device, fresh, true); });
    emit changed();
}

QString Controller::guess(const QString &path) const
{
    const auto *p = dlc_device_of_image(QFile::encodeName(path).constData());
    return p ? QString::fromUtf8(p->name) : QString();
}

void Controller::add(const QString &path, const QString &device)
{
    if (switching) return;
    const QByteArray rom = Storage::read(path, PS_ROM_SIZE);
    const QString detected = guess(path);
    const QString selected = device.isEmpty() ? detected : device;
    if (selected.isEmpty()) {
        report(tr("Could not detect the model. Select it manually."));
        return;
    }
    auto probe = std::make_unique<TamaSession>();
    if (!tama_open(probe.get(), device_find(selected.toUtf8().constData()),
                   reinterpret_cast<const uint8_t *>(rom.constData()), rom.size())) {
        report(tr("The firmware file size or reset vector does not match this model."));
        return;
    }
    tama_close(probe.get());
    const QString id = QUuid::createUuid().toString().mid(1, 36);
    QDir directory(root);
    if (!directory.mkpath(id) || !Storage::write(directory.filePath(id + "/rom.bin"), rom)) {
        report(tr("Could not copy the firmware into the library."));
        return;
    }
    auto updated = library;
    updated.append(QVariantMap{{"id", id}, {"name", QFileInfo(path).completeBaseName()},
                               {"device", selected}});
    if (storeProfiles(updated)) startProfile(id, true);
}

void Controller::rename(const QString &id, const QString &name)
{
    if (name.trimmed().isEmpty()) return;
    auto updated = library;
    for (auto &item : updated) {
        auto data = item.toMap();
        if (data.value("id") != id) continue;
        data["name"] = name.trimmed().left(80);
        item = data;
        storeProfiles(updated);
        return;
    }
}

void Controller::remove(const QString &id)
{
    if (switching || QUuid(id).isNull() || QUuid(id).toString().mid(1, 36) != id || entry(id).isEmpty()) return;
    const int index = library.indexOf(entry(id));
    if (index < 0) return;
    const bool wasCurrent = current == id;
    if (wasCurrent) {
        closeDevice();
        settings.remove("current");
    }
    auto updated = library;
    updated.removeAt(index);
    if (!storeProfiles(updated)) return;
    forgetPet("tama/" + id);
    if (!QDir(root + "/" + id).removeRecursively())
        report(tr("Profile removed. Some files could not be deleted."));
}

QVariantList Controller::files(const QString &path) const
{
    QVariantList items;
    QDir folder(path);
    if (!folder.exists()) return items;
    for (const auto &file : folder.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                                                   QDir::DirsFirst | QDir::Name | QDir::IgnoreCase))
        items.append(QVariantMap{{"name", file.fileName()}, {"path", file.absoluteFilePath()},
                                 {"directory", file.isDir()}});
    return items;
}

QString Controller::parentPath(const QString &path) const
{
    QDir folder(path);
#ifdef TAMA_SAILFISH
    if (folder == QDir(documents())) return documents();
#endif
    folder.cdUp();
    return folder.absolutePath();
}

void Controller::save() { dispatch([](Worker &w) { w.save(true); }); }
void Controller::importSave(const QString &path) { dispatch([=](Worker &w) { w.importFrom(path); }); }
void Controller::exportSave(const QString &path) { dispatch([=](Worker &w) { w.exportTo(path); }); }
void Controller::installDlc(const QString &path) { dispatch([=](Worker &w) { w.installDlc(path); }); }
void Controller::setButtons(int mask)
{
    if (backlog && mask) return;
    dispatch([=](Worker &w) { w.setButtons(mask); });
}
void Controller::setDisplayOn(bool on)
{
    if (display == on) return;
    display = on;
    dispatch([=](Worker &w) { w.setDisplayOn(on); });
    emit displayChanged();
}
void Controller::setActive(bool active) { dispatch([=](Worker &w) { w.setActive(active); }); }

void Controller::togglePause()
{
    if (!loaded || switching) return;
    paused = !paused;
    const bool value = paused;
    dispatch([=](Worker &w) { w.setPaused(value); });
    emit changed();
}

bool Controller::bindSoftKeys(int left, int right)
{
    auto keys = preferences.value("bindings").toList();
    if (keys.size() < 9 || left == right) return false;
    for (int key : {left, right}) {
        if (key <= 0 || key == Qt::Key_unknown || key == Qt::Key_F1 || key == Qt::Key_F2 ||
            key == Qt::Key_Select || key == Qt::Key_Return || key == Qt::Key_Enter ||
            key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right ||
            key == Qt::Key_PowerOff || key == Qt::Key_VolumeDown || key == Qt::Key_VolumeUp ||
            key == Qt::Key_VolumeMute || keys.mid(0, 7).contains(key)) return false;
    }
    keys[7] = left;
    keys[8] = right;
    option("bindings", keys);
    return true;
}

void Controller::keyBinding(int action, int key)
{
    auto keys = preferences.value("bindings").toList();
    if (action < 0 || action >= keys.size() || key <= 0 || key == Qt::Key_unknown) return;
#ifdef TAMA_SAILFISH
    if (key == Qt::Key_F1 || key == Qt::Key_F2) {
        report(tr("This key is reserved by the phone."));
        return;
    }
#endif
    if (key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right ||
        key == Qt::Key_Return || (action < 7 && (key == Qt::Key_Escape || key == Qt::Key_Back ||
        key == Qt::Key_Menu || key == Qt::Key_Context1 || key == Qt::Key_Context2 || key == Qt::Key_Context4)) ||
        key == Qt::Key_Select || key == Qt::Key_Enter || key == Qt::Key_PowerOff ||
        key == Qt::Key_VolumeDown || key == Qt::Key_VolumeUp || key == Qt::Key_VolumeMute) {
        report(tr("This key is reserved for navigation or the system."));
        return;
    }
    const int previous = keys.indexOf(key);
    if (previous >= 0) keys[previous] = keys[action];
    keys[action] = key;
    option("bindings", keys);
}

void Controller::resetBindings() { option("bindings", defaultBindings()); }
QString Controller::keyName(int key) const
{
    if (key == Qt::Key_Back) return tr("Back");
    if (key == Qt::Key_Menu || key == Qt::Key_MenuKB) return tr("Menu");
    if (key >= 0x011f0000 && key < 0x01200000) return tr("Scan %1").arg(key - 0x011f0000);
    return QKeySequence(key).toString(QKeySequence::PortableText);
}






