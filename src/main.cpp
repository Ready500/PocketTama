#include "controller.h"
#include "storage.h"
#include "digimon.h"
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QDebug>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickView>
#include <QStandardPaths>
#ifdef TAMA_SAILFISH
#include <sailfishapp.h>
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
    explicit KeyLog(const Controller &controller) : controller(controller) {}
    bool eventFilter(QObject *, QEvent *event) override
    {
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
    const Controller &controller;
};

int main(int argc, char **argv)
{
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
#else
    application->setApplicationName("harbour-tamaemu");
#endif
    application->setApplicationVersion("0.2.0-rc46");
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
        digimon.setApplicationRunning(active || background);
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
    engine->addImageProvider("lcd", new LcdProvider(controller));
    engine->addImageProvider("digimon", new DigimonProvider(digimon));
#ifdef TAMA_SAILFISH
    view->setSource(QUrl("qrc:/qml/Sailfish.qml"));
    if (view->status() == QQuickView::Error) return 1;
    view->show();
#else
    desktop.load(QUrl("qrc:/qml/Desktop.qml"));
    if (desktop.rootObjects().isEmpty()) return 1;
#endif
    updateActivity();
    return application->exec();
}


