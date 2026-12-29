#include "controller.h"
#include "storage.h"
#include "digimon.h"
#include "pixdevice.h"
#include <QDir>
#include <QDateTime>
#include <QSaveFile>
#include <QGuiApplication>
#include "uifont.h"
#include <QLocale>
#include <QKeyEvent>
#include <QDebug>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickView>
#include <QResource>
#include <QStandardPaths>
#ifdef TAMA_SAILFISH
#include <sailfishapp.h>
#include <QLibrary>
#include <cstring>
#endif

class LcdProvider : public QQuickImageProvider
{
public:
    explicit LcdProvider(const Controller &controller)
        : QQuickImageProvider(QQuickImageProvider::Image), controller(controller) {}

    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        const QImage frame = controller.image();
        if (size) *size = frame.size();
        return frame;
    }
private:
    const Controller &controller;
};

class DigimonProvider : public QQuickImageProvider
{
public:
    explicit DigimonProvider(const Digimon &backend)
        : QQuickImageProvider(QQuickImageProvider::Image), backend(backend) {}

    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        const QImage image = backend.image();
        if (size) *size = image.size();
        return image;
    }
private:
    const Digimon &backend;
};

class KeyLog : public QObject
{
public:
    explicit KeyLog(Controller &controller) : controller(controller) {}
    bool eventFilter(QObject *target, QEvent *event) override
    {
#ifdef Q_OS_WIN
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_F8 && key->modifiers() == Qt::NoModifier) {
                if (key->isAutoRepeat()) return true;
                auto *window = qobject_cast<QQuickWindow *>(QGuiApplication::focusWindow());
                if (!window) return false;
                const auto base = QCoreApplication::applicationDirPath() + "/PocketTama-"
                    + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
                QString name = base + ".png";
                for (int i = 1; QFileInfo::exists(name); ++i)
                    name = base + "-" + QString::number(i) + ".png";
                QSaveFile file(name);
                if (!file.open(QIODevice::WriteOnly) || !window->grabWindow().save(&file, "PNG")
                        || !file.commit()) qWarning() << "Screenshot failed" << name;
                return true;
            }
        }
#endif
#ifdef TAMA_SAILFISH
        // Claim the Pix number row before Qt resolves application shortcuts.
        // A keypad rollover can also deliver a navigation key mid-chord.
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress ||
            event->type() == QEvent::KeyRelease) {
            auto *window = qobject_cast<QQuickView *>(target);
            auto *focus = window ? window->activeFocusItem() : nullptr;
            while (focus && focus->objectName() != QStringLiteral("pixView"))
                focus = focus->parentItem();
            if (focus && !controller.keyTestActive()) {
                const int code = static_cast<QKeyEvent *>(event)->key();
                const int pads = focus->property("held").toInt() & 7;
                const bool number = code >= Qt::Key_1 && code <= Qt::Key_3;
                const bool navigation = code == Qt::Key_Home || code == Qt::Key_HomePage ||
                    code == Qt::Key_Back || code == Qt::Key_Escape || code == Qt::Key_Backspace ||
                    code == Qt::Key_Close || code == Qt::Key_Exit;
                if ((number && event->type() == QEvent::ShortcutOverride) ||
                    (navigation && (pads & (pads - 1)))) {
                    event->accept();
                    return true;
                }
            }
        }
        // Some keypad buttons only have a scan code. Pass a stable bindable
        // value through the same press/release path, without guessing its role.
        if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)
            && qobject_cast<QQuickView *>(target)) {
            const auto *key = static_cast<const QKeyEvent *>(event);
            const auto scan = key->nativeScanCode();
            if (controller.keyTestActive()) {
                // Observe original values only on the test screen, before any
                // translation. Never collect text or write the events to disk.
                emit controller.keyTestEvent(key->key(), scan, key->nativeVirtualKey(),
                                             event->type() == QEvent::KeyPress, key->isAutoRepeat());
                if (key->key() == Qt::Key_F1 || key->key() == Qt::Key_F2 ||
                    key->key() == Qt::Key_PowerOff || key->key() == Qt::Key_VolumeUp ||
                    key->key() == Qt::Key_VolumeDown || key->key() == Qt::Key_VolumeMute)
                    return false;
                event->accept();
                return true;
            }
            if ((key->key() == 0 || key->key() == Qt::Key_unknown) && scan && scan <= 65535
                && key->text().isEmpty()) {
                QKeyEvent mapped(event->type(), 0x011f0000 + int(scan), key->modifiers(),
                                 scan, key->nativeVirtualKey(), key->nativeModifiers(),
                                 key->text(), key->isAutoRepeat(), key->count());
                QCoreApplication::sendEvent(target, &mapped);
                event->setAccepted(mapped.isAccepted());
                return true;
            }
        }
#else
        Q_UNUSED(target)
#endif
        if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) &&
            controller.options().value("debug").toBool()) {
            const auto *key = static_cast<const QKeyEvent *>(event);
            if (!key->isAutoRepeat())
                qInfo() << event->type() << "Qt" << key->key()
                        << "scan" << key->nativeScanCode() << "virtual" << key->nativeVirtualKey();
        }
        return false;
    }
private:
    Controller &controller;
};

class PixProvider : public QQuickImageProvider
{
public:
    explicit PixProvider(const PixDevice &device)
        : QQuickImageProvider(QQuickImageProvider::Image), device(device) {}

    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        const QImage frame = device.image();
        if (size) *size = frame.size();
        return frame;
    }
private:
    const PixDevice &device;
};

int main(int argc, char **argv)
{
#ifdef TAMA_SAILFISH
    // Run before creating the GUI or acquiring its single-instance lock.
    if (argc >= 3 && !std::strcmp(argv[1], "--pix-worker")) {
        QDir lib("/usr/lib64");
        const auto files = lib.entryList({"libpython3.*.so.1.0"}, QDir::Files, QDir::Time);
        for (const auto &file : files) {
            QLibrary runtime(lib.filePath(file));
            runtime.setLoadHints(QLibrary::ExportExternalSymbolsHint | QLibrary::PreventUnloadHint);
            using Main = int (*)(int, char **);
            auto run = reinterpret_cast<Main>(runtime.resolve("Py_BytesMain"));
            if (!run) continue;
            char noBytecode[] = "-B";
            char isolatedEnv[] = "-E";
            argv[1] = isolatedEnv;
            argv[2] = noBytecode;
            // Keep the script fixed even when invoked outside the GUI.
            const QDir bin(QFileInfo(QFileInfo("/proc/self/exe").canonicalFilePath()).absolutePath());
            const auto script = QDir::cleanPath(bin.filePath("../share/harbour-tamaemu/pix/boot_probe.py"));
            const auto cameraScript = QDir::cleanPath(bin.filePath("../share/harbour-tamaemu/pix/sailfish_camera.py"));
            if (argc < 4) return 78;
            const auto requested = QString::fromLocal8Bit(argv[3]);
            if (requested != script && !(requested == cameraScript && argc == 6 &&
                    (!std::strcmp(argv[4], "0") || !std::strcmp(argv[4], "1")) &&
                    (!std::strcmp(argv[5], "gst") || !std::strcmp(argv[5], "raw")))) return 78;
            return run(argc, argv);
        }
        return 78;
    }
#endif
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
#endif
#ifdef TAMA_SAILFISH
    std::unique_ptr<QGuiApplication> application(SailfishApp::application(argc, argv));
#else
    std::unique_ptr<QGuiApplication> application(new QGuiApplication(argc, argv));
#endif
#ifdef TAMA_SAILFISH
    application->setOrganizationName("org.tamaemu");
    application->setApplicationName("CallbackEdition");
    QResource::registerResource(QStringLiteral("/usr/share/harbour-tamaemu/artwork.rcc"));
#else
    application->setApplicationName("harbour-tamaemu");
#endif
    application->setApplicationVersion("0.2.0-rc137");
    setInterfaceFont();
    QString root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#ifdef Q_OS_WIN
    const QDir installDirectory(QCoreApplication::applicationDirPath());
    if (installDirectory.exists("portable-vm"))
        root = installDirectory.filePath("vm-data");
#endif
    if (!QDir().mkpath(root)) return 1;
    QLockFile instance(root + "/running.lock");
    if (!instance.tryLock()) return 2;
    Storage::configureApplicationClock(root + "/application-time");
    Controller controller(root);
    Digimon digimon(root);
    PixDevice pix(root);
    KeyLog keys(controller);
    application->installEventFilter(&keys);
    int lastActive = -1;
    const auto updateActivity = [&] {
#ifdef Q_OS_WIN
        // A live desktop session keeps playing while focus is in another window.
        const bool active = true;
#else
        const bool active = application->applicationState() == Qt::ApplicationActive && controller.displayIsOn();
#endif
        const bool background = controller.options().value("background").toBool();
        Storage::setApplicationClockRunning(active || background);
        if (lastActive != int(active)) {
            lastActive = int(active);
            controller.setActive(active);
        }
        digimon.setForeground(application->applicationState() == Qt::ApplicationActive && controller.displayIsOn());
        digimon.setApplicationRunning(active || background);
        const auto pixOptions = controller.options();
        pix.setDeviceSync(pixOptions.value("pixSync").toBool());
#ifdef TAMA_SAILFISH
        pix.setAlarmWake(background);
#endif
        pix.setActive(application->applicationState() == Qt::ApplicationActive && controller.displayIsOn());
        pix.setSpeedFix(pixOptions.value("speedFix", true).toBool());
        pix.setMirrorSelfieCamera(pixOptions.value("mirrorSelfieCamera", true).toBool());
        pix.setVolume(pixOptions.value("mute").toBool() ? 0 : pixOptions.value("volume").toInt());
    };
    QObject::connect(application.get(), &QGuiApplication::applicationStateChanged, &controller, updateActivity);
    QObject::connect(&controller, &Controller::displayChanged, &controller, updateActivity);
    QObject::connect(&controller, &Controller::changed, &controller, updateActivity);
    QTimer clockFlush;
    QObject::connect(&clockFlush, &QTimer::timeout, &controller, &Storage::flushApplicationClock);
    clockFlush.start(10000);
    QObject::connect(application.get(), &QCoreApplication::aboutToQuit, &controller,
                     [] { Storage::setApplicationClockRunning(false); });
#ifdef TAMA_SAILFISH
    std::unique_ptr<QQuickView> view(SailfishApp::createView());
    QQmlEngine *engine = view->engine();
#else
    QQmlApplicationEngine desktop;
    QQmlEngine *engine = &desktop;
#endif
    engine->rootContext()->setContextProperty("app", &controller);
    engine->rootContext()->setContextProperty("digimon", &digimon);
    engine->rootContext()->setContextProperty("pix", &pix);
    engine->addImageProvider("lcd", new LcdProvider(controller));
    engine->addImageProvider("digimon", new DigimonProvider(digimon));
    engine->addImageProvider("pix", new PixProvider(pix));
#ifdef TAMA_SAILFISH
    view->setSource(QUrl("qrc:/qml/Sailfish.qml"));
    if (view->status() == QQuickView::Error) return 1;
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->showFullScreen();
#else
    desktop.load(QUrl("qrc:/qml/Desktop.qml"));
    if (desktop.rootObjects().isEmpty()) return 1;
#endif
    updateActivity();
    return application->exec();
}


