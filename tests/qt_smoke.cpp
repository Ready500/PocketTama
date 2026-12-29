#include "controller.h"
#include "uifont.h"
#include "digimon.h"
#include "storage.h"
#include "pixdevice.h"
#include "pixaudioqueue.h"
#include <cstring>
#include "p1core.h"
#include "gpce4.h"
extern "C" {
#include "../vendor/connection-v3/v3cpu.h"
}
#include <QDir>
#include <QDateTime>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

template<class Backend>
class TestImage : public QQuickImageProvider
{
public:
    explicit TestImage(const Backend &app) : QQuickImageProvider(Image), app(app) {}
    QImage requestImage(const QString &, QSize *size, const QSize &) override
    {
        if (size) *size = app.image().size();
        return app.image();
    }
private:
    const Backend &app;
};
using TestLcd = TestImage<Controller>;

static bool selectMenuRow(QQuickWindow *window, QObject *view, const QString &name)
{
    const auto rows = view->property("rows").value<QJSValue>().toVariant().toList();
    for (const auto &row : rows) {
        if (row.toMap().value("name").toString() == name) {
            QTest::keyClick(window, Qt::Key_Return);
            return true;
        }
        QTest::keyClick(window, Qt::Key_Down);
    }
    return false;
}

class Smoke : public QObject
{
    Q_OBJECT
private slots:
    void callbackLensRotation()
    {
        QByteArray raw(320 * 240 * 2, Qt::Uninitialized);
        for (int i = 0; i < raw.size(); ++i)
            raw[i] = char((i * 13 + i / 640 * 17) & 255);
        QVideoFrame frame(raw.size(), QSize(320, 240), 640, QVideoFrame::Format_YUYV);
        QVERIFY(frame.map(QAbstractVideoBuffer::WriteOnly));
        std::copy(raw.constBegin(), raw.constEnd(), frame.bits());
        frame.unmap();
        for (int lens = 0; lens < 2; ++lens) {
            const auto direct = PixCameraSurface::packDirect(raw.constData(), lens);
            QCOMPARE(direct, PixCameraSurface::pack(frame, lens ? 270 : 90, false));
            const auto selfie = PixCameraSurface::mirrorYuyv(direct);
            QCOMPARE(PixCameraSurface::mirrorYuyv(selfie), direct);
            for (int row = 0; row < 240; ++row) {
                const int start = row * 640;
                QCOMPARE(selfie.mid(start, 4), QByteArray()
                         .append(direct[start + 638]).append(direct[start + 637])
                         .append(direct[start + 636]).append(direct[start + 639]));
            }
        }
    }

    void sleepingLibraryPreview()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto path = folder.filePath("preview.png");
        QImage lcd(32, 32, QImage::Format_ARGB32);
        lcd.fill(Qt::black);
        QVERIFY(lcd.save(path));
        QVERIFY(Storage::previewUrl(path).isEmpty());
        lcd.fill(Qt::transparent);
        lcd.setPixel(4, 5, qRgb(20, 20, 20));
        Storage::writePreview(path, lcd);
        QCOMPARE(Storage::previewUrl(path), QUrl::fromLocalFile(path));
        const auto saved = QImage(path);
        lcd.fill(Qt::black);
        Storage::writePreview(path, lcd);
        QCOMPARE(QImage(path), saved);
        lcd.fill(Qt::transparent);
        Storage::writePreview(path, lcd);
        QCOMPARE(QImage(path), saved);
    }

    void callbackSoftKeys()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const int scanLeft = 0x011f00a1, scanRight = 0x011f00a2;
        {
            Controller app(folder.path());
            const auto before = app.options().value("bindings");
            QVERIFY(!app.bindSoftKeys(Qt::Key_F1, Qt::Key_F2));
            QVERIFY(!app.bindSoftKeys(scanLeft, scanLeft));
            QVERIFY(!app.bindSoftKeys(scanLeft, Qt::Key_Select));
            QVERIFY(!app.bindSoftKeys(Qt::Key_1, scanRight));
            QCOMPARE(app.options().value("bindings"), before);
            QVERIFY(app.bindSoftKeys(scanLeft, scanRight));
        }
        Controller reopened(folder.path());
        const auto keys = reopened.options().value("bindings").toList();
        QCOMPARE(keys.at(7).toInt(), scanLeft);
        QCOMPARE(keys.at(8).toInt(), scanRight);
    }

    void persistedSoftKeys()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QFile ini(folder.filePath("settings.ini"));
        QVERIFY(ini.open(QIODevice::WriteOnly));
        ini.write("[General]\nbindings=49, 50, 51, 42, 35, 48, 16777269, 16777265, 16777264\n");
        ini.close();
        Controller app(folder.path());
        const auto keys = app.options().value("bindings").toList();
        QCOMPARE(keys.size(), 9);
        for (const auto &key : keys) QCOMPARE(key.type(), QVariant::Int);
        QCOMPARE(keys[7].toInt(), int(Qt::Key_F2));
        QCOMPARE(keys[8].toInt(), int(Qt::Key_F1));
    }

    void initTestCase() { setInterfaceFont(); }

    void globalAudioSmoothing()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        {
            Controller app(folder.path());
            QVERIFY(!app.options().value("audioSmoothing").toBool());
            app.option("audioSmoothing", true);
            app.rememberPet("digimon/digicolr");
            app.deviceOption("audioSmoothing", false);
            QVERIFY(app.optionsFor("digimon/digicolr").value("audioSmoothing").toBool());
            QVERIFY(app.optionsFor("tama/other").value("audioSmoothing").toBool());
        }
        Controller reopened(folder.path());
        QVERIFY(reopened.options().value("audioSmoothing").toBool());
        Digimon digimon(folder.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &reopened);
        engine.rootContext()->setContextProperty("digimon", &digimon);
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *view = window->findChild<QObject *>("emulatorView");
        QVERIFY(view);
        QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("settings"))));
        QVERIFY(selectMenuRow(window, view, "Audio Smoothing"));
        QVERIFY(!reopened.options().value("audioSmoothing").toBool());

        QByteArray raw(160, '\0');
        for (int i = 0; i < raw.size(); i += 2)
            qToLittleEndian<qint16>(i < 80 ? 9000 : -9000, reinterpret_cast<uchar *>(raw.data() + i));
        QByteArray whole = raw;
        AudioSmoothing continuous;
        continuous.process(whole, 44100);
        AudioSmoothing streamed;
        auto first = raw.left(80);
        auto second = raw.mid(80);
        streamed.process(first, 44100);
        streamed.process(second, 44100);
        QVERIFY(whole != raw);
        QCOMPARE(first + second, whole);
    }

    void digimonFirmware()
    {
        const QString classics = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CLASSIC_ROMS"));
        const QString color = QString::fromLocal8Bit(qgetenv("TAMA_TEST_COLOR_ROMS"));
        if (classics.isEmpty() || color.isEmpty()) QSKIP("Digimon ROM probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Digimon app(folder.path());
        QSignalSpy started(&app, &Digimon::started);
        QSignalSpy frames(&app, &Digimon::frameChanged);
        app.start("digimon", QDir(color).filePath("digicolr.zip"));
        QTRY_VERIFY(!app.busy());
        QVERIFY(!app.hasFirmware("digimon"));
        for (const auto &model : app.models()) {
            const QString id = model.toMap().value("id").toString();
            const QString path = QDir(id == "digicolr" ? color : classics).filePath(id + ".zip");
            started.clear();
            frames.clear();
            app.start(id, path);
            QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 12000);
            QVERIFY(app.hasFirmware(id));
            QCOMPARE(app.image().size(), id == "digicolr" ? QSize(96, 96) : QSize(320, 310));
            QCOMPARE(app.monochrome(), id != "digicolr");
            QTest::qWait(1100);
            app.buttons(4);
            QTest::qWait(250);
            app.buttons(0);
            QTRY_VERIFY_WITH_TIMEOUT(frames.count() >= 3, 5000);
            if (id == "digicolr" || id == "digimon") {
                for (int cycle = 0; cycle < 5; ++cycle) {
                    app.setForeground(false);
                    QTest::qWait(70);
                    QVERIFY(app.running());
                    app.setForeground(true);
                    QTest::qWait(85);
                    QVERIFY(app.running());
                }
                QCOMPARE(started.count(), 1);
                QVERIFY(!app.image().isNull());
            }
            const auto savePath = folder.filePath("digimon/" + id + (id == "digicolr" ? "/gpce4.tamasave" : "/p1.tamasave"));
            QImage colorSavedFrame;
            QByteArray colorSnapshot;
            if (id == "digicolr") {
                // Save a settled LCD, not an intermediate animation frame.
                QTRY_VERIFY_WITH_TIMEOUT(([&] {
                    colorSavedFrame = app.image();
                    QTest::qWait(500);
                    return colorSavedFrame == app.image();
                })(), 15000);
                app.togglePause();
                app.save();
                QTRY_VERIFY(QFileInfo(savePath).size() > 0);
                colorSnapshot = Storage::read(savePath, 1024 * 1024);
                QVERIFY(!colorSnapshot.isEmpty());
                const auto romId = colorSnapshot.mid(24, 32);
                QByteArray flash, state;
                qint64 stamp = 0;
                double pending = 0;
                QVERIFY(Storage::unpack(colorSnapshot, romId, 0, flash, state, stamp, pending));
                QCOMPARE(pending, 0.0);
                // Simulate an older release stopped partway through replay.
                colorSnapshot = Storage::snapshot(romId, {}, state, stamp - 18000000, 3600.0);
            }
            if (app.monochrome()) {
                app.save();
                QTRY_VERIFY(QFileInfo::exists(savePath));
                app.setLcdShadow(false);
                const QImage layer = app.image();
                app.setLcdShadow(true);
                const QImage shaded = app.image();
                bool hasShadow = false;
                for (int y = 2; y < layer.height() && !hasShadow; ++y)
                    for (int x = 2; x < layer.width() && !hasShadow; ++x)
                        hasShadow = qAlpha(layer.pixel(x, y)) == 0 &&
                                    qAlpha(layer.pixel(x - 2, y - 2)) > 128 &&
                                    qAlpha(shaded.pixel(x, y)) > 0;
                QVERIFY(hasShadow);
                app.setLcdShadow(false);
                QCOMPARE(app.image(), layer);
                app.setLcdShadow(true);
                const QImage symbols = app.classicSymbols();
                QCOMPARE(symbols.size(), layer.size());
                QCOMPARE(layer.format(), QImage::Format_ARGB32_Premultiplied);
                QCOMPARE(qAlpha(layer.pixel(0, 0)), 0);
                bool hasDarkSegment = false;
                bool hasFaintSymbol = false;
                for (int y = 0; y < layer.height() && !hasDarkSegment; ++y) {
                    const auto *row = reinterpret_cast<const QRgb *>(layer.constScanLine(y));
                    hasDarkSegment = std::any_of(row, row + layer.width(),
                                                 [](QRgb pixel) { return qAlpha(pixel) > 128; });
                }
                QVERIFY(hasDarkSegment);
                for (int y = 0; y < layer.height() && !hasFaintSymbol; ++y) {
                    for (int x = 0; x < layer.width() && !hasFaintSymbol; ++x) {
                        const int alpha = qAlpha(layer.pixel(x, y));
                        hasFaintSymbol = qAlpha(symbols.pixel(x, y)) > 160 && alpha > 20 && alpha < 75;
                    }
                }
                QVERIFY(hasFaintSymbol);
            }
            app.stop();
            QTRY_VERIFY(!app.busy());
            QVERIFY(app.property("notice").toString().isEmpty());
            if (app.monochrome())
                QVERIFY(QFileInfo::exists(savePath));
            for (int restart = 0; restart < 2; ++restart) {
                // Both restores must start at the captured frame. The first
                // shutdown otherwise overwrites it, and elapsed host time
                // advances the animation before the comparison.
                struct RestoreClock {
                    bool active;
                    ~RestoreClock() { if (active) Storage::configureApplicationClock(QString()); }
                } clockGuard{id == "digicolr"};
                if (clockGuard.active) {
                    QVERIFY(Storage::write(savePath, colorSnapshot));
                    Storage::configureApplicationClock(folder.filePath("inactive-clock"));
                }
                started.clear();
                app.start(id);
                QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 20000);
                QCOMPARE(app.image().size(), id == "digicolr" ? QSize(96, 96) : QSize(320, 310));
                if (id == "digicolr") {
                    QCOMPARE(app.property("catchUpSeconds").toInt(), 0);
                    QTRY_COMPARE_WITH_TIMEOUT(app.image(), colorSavedFrame, 5000);
                    app.setForeground(false);
                    const auto frozen = frames.count();
                    QTest::qWait(300);
                    QCOMPARE(frames.count(), frozen);
                    app.setForeground(true);
                    app.hardwareReset();
                    QVERIFY(QFileInfo(savePath + ".pre-reset").size() > 0);
                    QVERIFY(app.running());
                }
                app.stop();
                QTRY_VERIFY(!app.busy());
                QVERIFY(app.property("notice").toString().isEmpty());
            }
        }

        constexpr int vector = 0x400000;
        QByteArray rom(vector + 4096, 0);
        rom[vector] = 8;
        rom[vector + 2] = char(0x40);
        rom[vector + 3] = 2;
        rom[vector + 9] = 0x1e;
        const QString path = folder.filePath("test.bin");
        QVERIFY(Storage::write(path, rom));
        QString tamaId;
        {
            Controller controller(folder.path());
            controller.option("mute", true);
            QQmlApplicationEngine engine;
            engine.rootContext()->setContextProperty("app", &controller);
            engine.rootContext()->setContextProperty("digimon", &app);
            engine.addImageProvider("lcd", new TestLcd(controller));
            engine.addImageProvider("digimon", new TestImage<Digimon>(app));
            engine.load(QUrl("qrc:/qml/Desktop.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            auto *view = window->findChild<QObject *>("emulatorView");
            QVERIFY(view);
            controller.add(path, "idl");
            QTRY_COMPARE(view->property("screen").toString(), QString("play"));
            tamaId = controller.currentId();
            QTest::keyClick(window, Qt::Key_Escape);
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(view->property("screen").toString(), QString("library"));
            QTest::keyClick(window, Qt::Key_Right);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
            QVERIFY(!controller.property("loaded").toBool());
            QCOMPARE(controller.property("lastPet").toString(), QString("digimon/digimon"));
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(app.running());
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            QVERIFY(selectMenuRow(window, view, view->property("backdropTitle").toString()));
            QTRY_COMPARE(view->property("screen").toString(), QString("backdrops"));
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(controller.options().value("digimonBackdrop").toInt(), 1);
            QTRY_COMPARE(app.volume(), 0);
            QVERIFY(selectMenuRow(window, view, "LCD Shadow"));
            QCOMPARE(controller.options().value("lcdShadow").toBool(), false);
            QCOMPARE(controller.optionsFor("digimon/digimonv2").value("lcdShadow").toBool(), true);
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            QVERIFY(selectMenuRow(window, view, "Mute"));
            QTRY_COMPARE(app.volume(), 70);
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            QVERIFY(selectMenuRow(window, view, "Volume"));
            QTRY_COMPARE(app.volume(), 80);
            QCOMPARE(controller.optionsFor("digimon/digimonv2").value("volume").toInt(), 70);
            app.stop();
            QTRY_VERIFY(!app.busy());
        }
        Controller reopened(folder.path());
        QCOMPARE(reopened.property("lastPet").toString(), QString("digimon/digimon"));
        QVERIFY(!reopened.property("loaded").toBool());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &reopened);
        engine.rootContext()->setContextProperty("digimon", &app);
        engine.addImageProvider("lcd", new TestLcd(reopened));
        engine.addImageProvider("digimon", new TestImage<Digimon>(app));
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *view = window->findChild<QObject *>("emulatorView");
        QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
        QCOMPARE(view->property("backdrop").toInt(), 1);
        QCOMPARE(app.volume(), 80);
        QVariant backdropName;
        QVERIFY(QMetaObject::invokeMethod(view, "backdropName", Q_RETURN_ARG(QVariant, backdropName),
                                         Q_ARG(QVariant, QVariant(1))));
        QCOMPARE(backdropName.toString(), QString("Field 1"));
        QVERIFY(QMetaObject::invokeMethod(view, "openDigimon", Q_ARG(QVariant, QVariant("digicolr")),
                                         Q_ARG(QVariant, QVariant(QString())), Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_COMPARE(view->property("screen").toString(), QString("library"));
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_COMPARE(view->property("screen").toString(), QString("digimonPlay"));
        QTest::keyClick(window, Qt::Key_F2);
        QTRY_COMPARE(view->property("screen").toString(), QString("menu"));
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_COMPARE(view->property("screen").toString(), QString("digimonPlay"));
        QCOMPARE(app.property("modelId").toString(), QString("digicolr"));
        QCOMPARE(app.volume(), 0);
        QTest::keyClick(window, Qt::Key_0);
        QTRY_COMPARE(app.volume(), 70);
        QTest::keyClick(window, Qt::Key_0);
        QTRY_COMPARE(app.volume(), 0);
        QVERIFY(QMetaObject::invokeMethod(view, "openTama", Q_ARG(QVariant, QVariant(tamaId))));
        QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("play"), 20000);
        QVERIFY(!app.busy());
        QCOMPARE(reopened.property("lastPet").toString(), "tama/" + tamaId);
        QCOMPARE(reopened.options().value("digimonBackdrop").toInt(), 0);
        QVERIFY(app.resetState("digimon"));
        QVERIFY(app.hasFirmware("digimon"));
        QVERIFY(!QFileInfo::exists(folder.filePath("digimon/digimon/p1.tamasave")));
        QVERIFY(app.erase("digimon"));
        QVERIFY(!app.hasFirmware("digimon"));
    }


    void classicTamagotchiFirmware()
    {
        const QString roms = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CLASSIC_TAMA_ROMS"));
        if (roms.isEmpty()) QSKIP("Classic Tamagotchi ROM probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Controller controller(folder.path());
        Digimon app(folder.path());

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &controller);
        engine.rootContext()->setContextProperty("digimon", &app);
        engine.addImageProvider("lcd", new TestLcd(controller));
        engine.addImageProvider("digimon", new TestImage<Digimon>(app));
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *view = engine.rootObjects().first()->findChild<QObject *>("emulatorView");
        QVERIFY(view);
        const auto menuLabels = [view](const QString &screen) {
            QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant(screen)));
            QStringList labels;
            for (const auto &row : view->property("rows").value<QJSValue>().toVariant().toList())
                labels.append(row.toMap().value("name").toString());
            return labels;
        };
        QCOMPARE(menuLabels("new"), (QStringList{"Classic Tama", "Color Tama", "Classic Digi", "Color Digi"}));
        QVERIFY(menuLabels("colorTama").contains("Tamagotchi iD L"));
        QVERIFY(menuLabels("classicTama").contains("Tamagotchi Connection V3"));
        QCOMPARE(menuLabels("classicDigi").size(), 3);
        QCOMPARE(menuLabels("colorDigi"), (QStringList{"Digital Monster Color Ver. 1"}));
        QCOMPARE(app.classicTamaModels().size(), 3);
        for (const auto &model : app.classicTamaModels()) {
            const QString id = model.toMap().value("id").toString();
            QVERIFY(QMetaObject::invokeMethod(view, "openDigimon", Q_ARG(QVariant, QVariant(id)),
                        Q_ARG(QVariant, QVariant(QDir(roms).filePath(id + ".zip"))), Q_ARG(QVariant, QVariant())));
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 15000);
            QVERIFY(app.isClassicTama());
            QCOMPARE(view->property("backdropCount").toInt(), 4);
            QCOMPARE(view->property("backdrop").toInt(), 2);
            QCOMPARE(app.image().size(), QSize(320, 310));
            QVERIFY(!app.classicSymbols().isNull());
            QCOMPARE(qAlpha(app.image().pixel(0, 0)), 0);
            const QImage shaded = app.image();
            controller.deviceOption("lcdShadow", false);
            QVERIFY(app.image() != shaded);
            const QImage gray = app.image();
            controller.deviceOption("lcdColor", 4);
            const QImage mint = app.image();
            QVERIFY(mint != gray);
            QCOMPARE(controller.optionsFor("digimon/digimon").value("lcdColor").toInt(), 0);
            for (int y = 0; y < gray.height(); ++y)
                for (int x = 0; x < gray.width(); ++x)
                    QCOMPARE(qAlpha(mint.pixel(x, y)), qAlpha(gray.pixel(x, y)));
            controller.deviceOption("lcdColor", 0);
            QCOMPARE(app.image(), gray);
            app.buttons(id == "tamaang" ? 8 : 1);
            QTest::qWait(100);
            app.buttons(0);
            QTest::qWait(100);
            app.save();
            const QString save = folder.filePath("digimon/" + id + "/p1.tamasave");
            QTRY_VERIFY(QFileInfo::exists(save));
            app.stop();
            QTRY_VERIFY(!app.busy());
            QVERIFY(app.property("notice").toString().isEmpty());
        }
    }

    void restoredTimeAndIntegrity()
    {
        constexpr qint64 Saved = 1'700'000'000'000;
        for (qint64 seconds : {600, 3600, 28800, 86400, 259200}) {
            QCOMPARE(Storage::restoreDebt(Saved + seconds * 1000, Saved, 15), double(seconds + 15));
        }
        QCOMPARE(Storage::restoreDebt(Saved - 3600000, Saved, 15), 15.0);
        QCOMPARE(Storage::restoreDebt(Saved + qint64(60) * 86400 * 1000, Saved, 15), Storage::MaxPending);
        const QDateTime stamp = QDateTime::fromMSecsSinceEpoch(Saved, Qt::UTC);
        QCOMPARE(Storage::restoreDebt(stamp.toOffsetFromUtc(7200).toMSecsSinceEpoch(), Saved, 0), 0.0);
        const QByteArray id = QCryptographicHash::hash("firmware", QCryptographicHash::Sha256);
        const QByteArray flash("flash"), state("emustate");
        QByteArray decodedFlash, decodedState;
        qint64 decodedTime = 0;
        double decodedDebt = 0;
        auto blob = Storage::snapshot(id, flash, state, Saved, 20);
        QVERIFY(Storage::unpack(blob, id, flash.size(), decodedFlash, decodedState, decodedTime, decodedDebt));
        QCOMPARE(decodedFlash, flash);
        QCOMPARE(decodedState, state);
        QCOMPARE(decodedTime, Saved);
        QCOMPARE(decodedDebt, 20.0);
        blob[62] = 'x';
        QVERIFY(!Storage::unpack(blob, id, flash.size(), decodedFlash, decodedState, decodedTime, decodedDebt));
    }

    void realFirmware()
    {
        const auto rom = qgetenv("TAMA_TEST_ROM");
        const auto out = qgetenv("TAMA_TEST_OUTPUT");
        if (rom.isEmpty() || out.isEmpty()) QSKIP("Firmware probe disabled");
        QTemporaryDir folder;
        QImage saved;
        {
            Controller app(folder.path());
            Digimon digimon(folder.path());
            app.setActive(true);
            QQmlApplicationEngine engine;
            engine.rootContext()->setContextProperty("app", &app);
            engine.rootContext()->setContextProperty("digimon", &digimon);
            engine.addImageProvider("lcd", new TestLcd(app));
            engine.load(QUrl("qrc:/qml/Desktop.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            QSignalSpy opened(&app, &Controller::sessionOpened);
            app.add(QString::fromLocal8Bit(rom), "idl");
            QTRY_COMPARE(opened.size(), 1);
            QTest::qWait(5000);
            int step = 0;
            auto capture = [&] {
                return app.image().scaled(384, 384).save(QString::fromLocal8Bit(out) + "/" + QString::number(step++) + ".png");
            };
            QVERIFY(capture());
            for (char key : qgetenv("TAMA_TEST_KEYS")) {
                if (key == '.') {
                    QTest::qWait(2000);
                    QVERIFY(capture());
                    continue;
                }
                QVERIFY(key >= '1' && key <= '3');
                QTest::keyPress(window, Qt::Key_1 + key - '1');
                QTest::qWait(230);
                QTest::keyRelease(window, Qt::Key_1 + key - '1');
                QTest::qWait(430);
                QVERIFY(capture());
            }
            app.option("catchUp", false);
            app.togglePause();
            QTest::qWait(200);
            saved = app.image();
        }
        Controller reopened(folder.path());
        QSignalSpy opened(&reopened, &Controller::sessionOpened);
        QTRY_COMPARE(opened.size(), 1);
        QTRY_COMPARE(reopened.image(), saved);
    }

    void firmwareDisplayTimeout_data()
    {
        QTest::addColumn<QString>("model");
        QTest::addColumn<QString>("file");
        QTest::newRow("Tamagotchi_P_ENG_Patch") << QStringLiteral("ps") << QStringLiteral("Tamagotchi_P_ENG_Patch.bin");
        QTest::newRow("fw_tg13_jp_v43_2009_10_03_iD") << QStringLiteral("id") << QStringLiteral("fw_tg13_jp_v43_2009_10_03_iD.bin");
        QTest::newRow("fw_tg13_jp_v48_2010_09_17_iD_Lovely_Melody") << QStringLiteral("id-melody") << QStringLiteral("fw_tg13_jp_v48_2010_09_17_iD_Lovely_Melody.bin");
        QTest::newRow("fw_tg14_en_v53_2012_04_30_iDLE") << QStringLiteral("idl") << QStringLiteral("fw_tg14_en_v53_2012_04_30_iDLE.bin");
        QTest::newRow("Tamagotchi_4UPlus_EN") << QStringLiteral("4u") << QStringLiteral("Tamagotchi_4UPlus_EN.bin");
        QTest::newRow("4UPlusEN") << QStringLiteral("4u") << QStringLiteral("4UPlusEN.bin");
        QTest::newRow("Tamagotchi_4U_JP") << QStringLiteral("4u-plain") << QStringLiteral("Tamagotchi_4U_JP.bin");
        QTest::newRow("fw_+color") << QStringLiteral("plus-color") << QStringLiteral("fw_+color.bin");
        QTest::newRow("fw_hexagontchi") << QStringLiteral("plus-color-hexa") << QStringLiteral("fw_hexagontchi.bin");
    }

    void firmwareDisplayTimeout()
    {
        QFETCH(QString, model);
        QFETCH(QString, file);
        const auto directory = qEnvironmentVariable("TAMA_TEST_FIRMWARE_DIR");
        if (directory.isEmpty()) QSKIP("Firmware probe disabled");
        const auto rom = Storage::read(QDir(directory).filePath(file), PS_ROM_SIZE);
        const auto cleanup = [](TamaSession *session) { tama_close(session); delete session; };
        std::unique_ptr<TamaSession, decltype(cleanup)> session(new TamaSession{}, cleanup);
        const auto *profile = device_find(model.toLatin1().constData());
        const auto *data = reinterpret_cast<const uint8_t *>(rom.constData());
        QVERIFY(tama_open(session.get(), profile, data, rom.size()));
        auto &core = session->core;
        while (core.emu_secs < 45) QVERIFY(tama_frame(session.get(), 0));
        QVERIFY(!core.lcd.sleep_out);
        for (int i = 0; i < 120; ++i)
            QVERIFY(tama_frame(session.get(), i < 4 && !core.lcd.sleep_out ? 2 : 0));
        QVERIFY(core.lcd.sleep_out && core.lcd.disp_on);

        QVERIFY(tama_open(session.get(), profile, data, rom.size()));
        core.no_sleep = true;
        while (core.emu_secs < 90) {
            QVERIFY(tama_frame(session.get(), 0));
            if (core.emu_secs > 2) QVERIFY(core.lcd.sleep_out && core.lcd.disp_on);
        }
        QVERIFY(!core.stay_awake);
        const auto commands = core.lcd.cmd_count;
        for (int i = 0; i < 120; ++i) QVERIFY(tama_frame(session.get(), i < 13 ? 2 : 0));
        QVERIFY(core.lcd.cmd_count > commands);
        core.no_sleep = false;
        while (core.emu_secs < 142) QVERIFY(tama_frame(session.get(), 0));
        QVERIFY(!core.lcd.sleep_out);
    }

    void foregroundStallKeepsLivePlay()
    {
        const auto directory = qEnvironmentVariable("TAMA_TEST_FIRMWARE_DIR");
        if (directory.isEmpty()) QSKIP("Firmware probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QVERIFY(QFile::copy(QDir(directory).filePath("Tamagotchi_P_ENG_Patch.bin"),
                            folder.filePath("rom.bin")));

        Worker worker;
        worker.setOptions(false, true, false, 0, false);
        worker.setActive(true);
        worker.open(folder.path(), "ps", true, true);
        QSignalSpy backlog(&worker, &Worker::catchUpChanged);
        QTest::qSleep(9000);
        QTRY_VERIFY_WITH_TIMEOUT(!backlog.isEmpty(), 5000);
        QCOMPARE(backlog.first().first().toInt(), 0);
        QTest::qWait(200);
        for (const auto &event : backlog) QCOMPARE(event.first().toInt(), 0);

        worker.setActive(false);
        QTest::qSleep(9000);
        worker.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(backlog.last().first().toInt() > 0, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backlog.last().first().toInt(), 0, 5000);
        worker.shutdown();
    }

    void catchUpFromSave()
    {
        const QString rom = QString::fromLocal8Bit(qgetenv("TAMA_TEST_ROM"));
        if (rom.isEmpty()) QSKIP("Firmware probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QString saved;
        {
            Controller app(folder.path());
            app.option("mute", true);
            QSignalSpy opened(&app, &Controller::sessionOpened);
            app.add(rom, "idl");
            QTRY_COMPARE(opened.size(), 1);
            saved = folder.filePath(app.currentId() + "/game.tamasave");
        }
        const auto romId = QCryptographicHash::hash(Storage::read(rom, PS_ROM_SIZE), QCryptographicHash::Sha256);
        QByteArray flash, state;
        qint64 stamp = 0;
        double debt = 0;
        QVERIFY(Storage::unpack(Storage::read(saved, 16 * 1024 * 1024), romId, PS_ROM_SIZE, flash, state, stamp, debt));
        const auto now = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(Storage::write(saved, Storage::snapshot(romId, flash, state, now - 60'000, 0)));
        QElapsedTimer elapsed;
        elapsed.start();
        Controller app(folder.path());
        app.setActive(true);
        QTRY_VERIFY(app.property("backlog").toInt() > 0);
        Digimon digimon(folder.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &app);
        engine.rootContext()->setContextProperty("digimon", &digimon);
        engine.addImageProvider("lcd", new TestLcd(app));
        engine.addImageProvider("digimon", new TestImage<Digimon>(digimon));
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *view = window->findChild<QQuickItem *>("emulatorView");
        auto *overlay = window->findChild<QQuickItem *>("catchUpOverlay");
        QVERIFY(view && overlay && overlay->isVisible());
        QTest::keyPress(window, Qt::Key_1);
        QCOMPARE(view->property("keyboard").toInt(), 0);
        QTest::keyClick(window, Qt::Key_F2);
        QCOMPARE(view->property("screen").toString(), QString("menu"));
        QTest::keyClick(window, Qt::Key_F1);
        QCOMPARE(view->property("screen").toString(), QString("play"));
        QTRY_COMPARE_WITH_TIMEOUT(app.property("backlog").toInt(), 0, 30000);
        QVERIFY(!overlay->isVisible());
        QCOMPARE(view->property("keyboard").toInt(), 0);
        QTest::keyRelease(window, Qt::Key_1);
        QTest::keyPress(window, Qt::Key_1);
        QCOMPARE(view->property("keyboard").toInt(), 1);
        QTest::keyRelease(window, Qt::Key_1);
        qInfo() << "60 seconds of Tamagotchi catch-up completed in" << elapsed.elapsed() << "ms";
    }

    void fastForwardNativeStates()
    {
        const auto dir = qEnvironmentVariable("TAMA_TEST_NATIVE_DIR");
        if (dir.isEmpty()) QSKIP("Native comparison disabled");
        const auto read = [&](const char *name) {
            return Storage::read(QDir(dir).filePath(name), 9 * 1024 * 1024);
        };
        const auto classic = read("digimon.bin");
        QCOMPARE(classic.size(), 16384);
        p1_open(reinterpret_cast<const uint8_t *>(classic.constData()), classic.size(), 1);
        QByteArray initial(int(p1_state_size()), 0), normal = initial, fast = initial;
        p1_save(initial.data());
        QVERIFY(p1_load(initial.constData()));
        for (int i = 0; i < 7680; ++i) QVERIFY(p1_run(256));
        p1_save(normal.data());
        QVERIFY(p1_load(initial.constData()));
        for (int i = 0; i < 960; ++i) QVERIFY(p1_run(2048));
        p1_save(fast.data());
        QCOMPARE(fast, normal);
        qInfo() << "Epson state matched";

        const auto rom = read("connection-v3-en.bin");
        QCOMPARE(rom.size(), 512 * 1024);
        v3_init(reinterpret_cast<const uint8_t *>(rom.constData()), rom.size());
        std::vector<uint8_t> start(v3_state_size()), slow(start), quick(start);
        v3_state_save(start.data());
        for (int i = 0; i < 480000; ++i) v3_run(64000);
        v3_state_save(slow.data());
        v3_reset();
        QVERIFY(v3_state_load(start.data(), start.size()));
        for (int i = 0; i < 7500; ++i) v3_run(4096000);
        v3_state_save(quick.data());
        QVERIFY(slow == quick);
        qInfo() << "Connection V3 state matched";

        const auto internal = read("internal_rom_221017a.bin"), flash = read("dmc_v1_base.bin");
        auto color = std::make_unique<Gpce4>(std::vector<uint8_t>(internal.begin(), internal.end()),
                                              std::vector<uint8_t>(flash.begin(), flash.end()));
        QVERIFY(color->valid());
        const auto before = color->saveState();
        QVERIFY(color->loadState(before));
        Gpce4::AudioFrame samples;
        for (int i = 0; i < 300; ++i) QVERIFY(color->advanceFrame(0, &samples));
        const auto real = color->saveState();
        QVERIFY(color->loadState(before));
        for (int i = 0; i < 300; ++i) QVERIFY(color->advanceFrame(0));
        QVERIFY(real == color->saveState());
        qInfo() << "Color state matched";
        // Complete initial setup. An untouched startup prompt powers off
        // instead of entering the normal home screen's LCD standby.
        QVERIFY(color->loadState(before));
        for (int i = 0; i < 320; ++i) {
            const auto key = (i >= 60 && i < 120) || (i >= 300 && i < 318) ? 4 :
                             i >= 180 && i < 198 ? 1 : i >= 240 && i < 258 ? 2 : 0;
            QVERIFY(color->advanceFrame(key));
        }
        QVERIFY(!color->displaySleeping());
        for (int i = 0; i < 60 * 90 && !color->displaySleeping(); ++i)
            QVERIFY(color->advanceFrame(0));
        QVERIFY(color->displaySleeping());
        const auto sleeping = color->saveState();
        QVERIFY(color->loadState(sleeping));
        QVERIFY(color->displaySleeping());
        for (int i = 0; i < 120 && !color->readyForWake(); ++i) QVERIFY(color->advanceFrame(0));
        QVERIFY(color->readyForWake());
        for (int i = 0; i < 120; ++i) QVERIFY(color->advanceFrame(i < 4 ? 2 : 0));
        QVERIFY(!color->displaySleeping());
    }

    void catchUpMatchesNormalSpeed()
    {
        const QString directory = QString::fromLocal8Bit(qgetenv("TAMA_TEST_FIRMWARE_DIR"));
        if (directory.isEmpty()) QSKIP("Firmware comparison disabled");
        const QMap<QString, QString> models{
            {"id", "fw_tg13_jp_v43_2009_10_03_iD.bin"},
            {"idl", "fw_tg14_en_v53_2012_04_30_iDLE.bin"},
            {"ps", "Tamagotchi_P_ENG_Patch.bin"},
            {"4u", "Tamagotchi_4UPlus_EN.bin"}};
        const auto cleanup = [](TamaSession *session) { tama_close(session); delete session; };
        for (auto model = models.cbegin(); model != models.cend(); ++model) {
            const auto rom = Storage::read(QDir(directory).filePath(model.value()), PS_ROM_SIZE);
            const auto *profile = device_find(model.key().toLatin1().constData());
            using Session = std::unique_ptr<TamaSession, decltype(cleanup)>;
            Session normal(new TamaSession{}, cleanup), fast(new TamaSession{}, cleanup);
            const auto *bytes = reinterpret_cast<const uint8_t *>(rom.constData());
            QVERIFY(tama_open(normal.get(), profile, bytes, rom.size()));
            QVERIFY(tama_open(fast.get(), profile, bytes, rom.size()));
            const auto payload = [](const Emu &core) {
                uint8_t *blob = nullptr;
                size_t size = 0;
                if (!state_encode(&core, "sf-4cd580a-01", &blob, &size, nullptr, 0)) return QByteArray();
                QByteArray result(reinterpret_cast<const char *>(blob), int(size));
                std::free(blob);
                // The raw Emu dump includes the host allocation address. Compare
                // the actual NOR contents separately, just as state_decode does.
                std::memset(result.data() + size - sizeof(Emu) + offsetof(Emu, rom), 0, sizeof(core.rom));
                return result;
            };
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 3600; ++i) QVERIFY(tama_frame(normal.get(), 0));
            const auto normalMs = timer.restart();
            for (int i = 0; i < 600; ++i) QVERIFY(tama_catchup_frames(fast.get(), 6));
            qInfo() << model.key() << "normal/optimized time (ms)" << normalMs << timer.elapsed();
            QCOMPARE(fast->core.pc, normal->core.pc);
            QCOMPARE(fast->core.cycles, normal->core.cycles);
            QCOMPARE(fast->core.rtc_seconds_counted, normal->core.rtc_seconds_counted);
            const auto reference = payload(normal->core);
            QVERIFY(!reference.isEmpty());
            const auto accelerated = payload(fast->core);
            qInfo() << model.key() << "state SHA256"
                    << QCryptographicHash::hash(reference, QCryptographicHash::Sha256).toHex()
                    << QCryptographicHash::hash(accelerated, QCryptographicHash::Sha256).toHex();
            QCOMPARE(accelerated, reference);
            QVERIFY(!std::memcmp(normal->core.rom, fast->core.rom, profile->rom_size));
            QCOMPARE(QByteArray(reinterpret_cast<const char *>(fast->core.ioram), IORAM_MAX),
                     QByteArray(reinterpret_cast<const char *>(normal->core.ioram), IORAM_MAX));
        }
    }

    void offlineReplay()
    {
        const auto classic = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CLASSIC_TAMA_ROMS"));
        const auto color = QString::fromLocal8Bit(qgetenv("TAMA_TEST_COLOR_ROMS"));
        const auto connection = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CONNECTION_ROM"));
        if (classic.isEmpty() || color.isEmpty() || connection.isEmpty()) QSKIP("Offline replay probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Digimon app(folder.path());
        for (const auto &id : {QStringLiteral("tama"), QStringLiteral("digicolr"), QStringLiteral("connectionv3")}) {
            const auto rom = id == "connectionv3" ? connection :
                             QDir(id == "tama" ? classic : color).filePath(id + ".zip");
            app.start(id, rom);
            QTRY_VERIFY_WITH_TIMEOUT(app.running(), 20000);
            app.stop();
            QTRY_VERIFY_WITH_TIMEOUT(!app.busy(), 12000);
            const auto statePath = "digimon/" + id + (id == "connectionv3" ? "/connection.sta" :
                                                      id == "digicolr" ? "/gpce4.tamasave" : "/p1.tamasave");
            QVERIFY(QFileInfo::exists(folder.filePath(statePath)));
            // Native snapshots store the wall-clock anchor inside the file.
            QTest::qWait(5100);
            int peak = 0;
            const auto watch = connect(&app, &Digimon::changed, &app, [&] {
                peak = qMax(peak, app.property("catchUpSeconds").toInt());
            });
            app.start(id);
            QTRY_VERIFY_WITH_TIMEOUT(peak >= 4, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(app.property("catchUpSeconds").toInt(), 0, 30000);
            QTRY_VERIFY_WITH_TIMEOUT(app.running(), 12000);
            disconnect(watch);
            app.stop();
            QTRY_VERIFY_WITH_TIMEOUT(!app.busy(), 12000);
        }
    }

    void connectionFirmware()
    {
        const auto rom = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CONNECTION_ROM"));
        if (rom.isEmpty()) QSKIP("Connection firmware probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Controller settings(folder.path());
        settings.option("mute", true);
        Digimon app(folder.path());
        app.setVolume(0);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &settings);
        engine.rootContext()->setContextProperty("digimon", &app);
        engine.addImageProvider("digimon", new TestImage<Digimon>(app));
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *view = window->findChild<QObject *>("emulatorView");
        QVERIFY(view);
        QSignalSpy frames(&app, &Digimon::frameChanged);
        app.start("connectionv3", rom);
        QVERIFY2(app.running(), qPrintable(app.property("notice").toString()));
        QVERIFY(app.isConnection());
        QCOMPARE(app.image().size(), QSize(468, 468));
        QCOMPARE(settings.options().value("lcdShadow").toBool(), true);
        QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(settings.options().value("lcdShadow").toBool(), false);
        const QImage lcd = app.image();
        QCOMPARE(qAlpha(lcd.pixel(15, 110)), 0);
        QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("lcdColors"))));
        const auto colors = view->property("rows").value<QJSValue>().toVariant().toList();
        QCOMPARE(colors.size(), 5);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(settings.options().value("lcdColor").toInt(), 2);
        QVERIFY(app.image() != lcd);
        settings.deviceOption("lcdColor", 0);
        QCOMPARE(app.image(), lcd);
        for (int cy : {40, 430}) {
            for (int cx : {47, 141, 234, 327, 421}) {
                QRect bounds;
                for (int y = cy - 24; y <= cy + 24; ++y)
                    for (int x = cx - 30; x <= cx + 30; ++x)
                        if (qAlpha(lcd.pixel(x, y)) > 0)
                            bounds |= QRect(x, y, 1, 1);
                QVERIFY(!bounds.isEmpty());
                QVERIFY(qAbs(bounds.center().x() - cx) <= 3);
                QVERIFY(qAbs(bounds.center().y() - cy) <= 3);
            }
        }
        for (int i = 1; i <= 9; ++i)
            QCOMPARE(QImage(QString(":/connection/backgrounds/%1.png").arg(i)).size(), QSize(468, 468));
        auto *backdrop = window->findChild<QObject *>("printedLcdBackground");
        QVERIFY(backdrop);
        QCOMPARE(settings.options().value("connectionBackdrop").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(view, "resumeDevice"));
        QTRY_COMPARE(backdrop->property("source").toUrl(), QUrl("qrc:/connection/backgrounds/1.png"));
        auto *lcdView = window->findChild<QQuickItem *>("lcdImage");
        QVERIFY(lcdView);
        const qreal baseLcdWidth = lcdView->width();
        const qreal basePixelRatio = view->property("pixelRatio").toReal();
        QVERIFY(baseLcdWidth > 0);
        QTest::keyClick(window, Qt::Key_F8);
        QTRY_COMPARE(window->width(), 960);
        QCOMPARE(window->height(), 1280);
        QCOMPARE(view->property("scale").toReal(), qreal(2));
        QCOMPARE(lcdView->width(), baseLcdWidth);
        QCOMPARE(view->property("pixelRatio").toReal(), basePixelRatio);
        QTest::keyClick(window, Qt::Key_F8);
        QTRY_COMPARE(window->width(), 480);
        QCOMPARE(window->height(), 640);
        QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(view->property("screen").toString(), QString("backdrops"));
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(settings.options().value("connectionBackdrop").toInt(), 0);
        QCOMPARE(settings.options().value("digimonBackdrop").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(view, "resumeDevice"));
        QTRY_COMPARE(backdrop->property("source").toUrl(), QUrl());
        QTRY_VERIFY(frames.count() > 1);
        QTest::qWait(2200);
        const auto output = QString::fromLocal8Bit(qgetenv("TAMA_TEST_OUTPUT"));
        if (!output.isEmpty()) app.image().save(QDir(output).filePath("connection-before.png"));
        const int initialFrames = frames.count();
        for (int mask : {2, 0, 1, 0, 2, 0, 4, 0}) {
            app.buttons(mask);
            QTest::qWait(200);
        }
        if (!output.isEmpty()) app.image().save(QDir(output).filePath("connection-after.png"));
        QTRY_VERIFY(frames.count() > initialFrames);
        const QImage matrix = app.image();
        const QRect matrixBounds(90, 99, 288, 270);
        bool hasMatrixPixels = false;
        for (int y = 65; y < 405; ++y) {
            for (int x = 0; x < matrix.width(); ++x) {
                if (qAlpha(matrix.pixel(x, y)) == 0) continue;
                QVERIFY(matrixBounds.contains(x, y));
                QCOMPARE(matrix.pixel(x, y), qRgb(37, 33, 32));
                QVERIFY((x - matrixBounds.x()) % 9 != 0);
                QVERIFY((y - matrixBounds.y()) % 9 != 0);
                hasMatrixPixels = true;
            }
        }
        QVERIFY(hasMatrixPixels);
        settings.deviceOption("lcdShadow", true);
        const QImage shadowed = app.image();
        bool hasShadow = false;
        for (int y = matrixBounds.top(); y <= matrixBounds.bottom(); ++y)
            for (int x = matrixBounds.left(); x <= matrixBounds.right(); ++x)
                hasShadow |= qAlpha(matrix.pixel(x, y)) == 0 && qAlpha(shadowed.pixel(x, y)) == 44;
        QVERIFY(hasShadow);
        if (!output.isEmpty()) shadowed.save(QDir(output).filePath("connection-shadow.png"));
        settings.deviceOption("lcdShadow", false);
        app.save();
        const auto save = folder.filePath("digimon/connectionv3/connection.sta");
        QVERIFY(QFileInfo::exists(save));
        app.stop();
        QVERIFY(!app.busy());
        app.start("connectionv3");
        QVERIFY2(app.running(), qPrintable(app.property("notice").toString()));
        QVERIFY(app.property("notice").toString().isEmpty());
        app.stop();
        QVERIFY(app.resetState("connectionv3"));
        QVERIFY(!QFileInfo::exists(save));
        QVERIFY(app.hasFirmware("connectionv3"));
        Controller reopened(folder.path());
        QCOMPARE(reopened.optionsFor("digimon/connectionv3").value("connectionBackdrop").toInt(), 0);
        QCOMPARE(reopened.optionsFor("digimon/connectionv3").value("lcdShadow").toBool(), false);
    }

    void pixAudioBurst()
    {
        for (int rate : {24000, 44100, 48000}) {
            for (int channels : {1, 2}) {
                const int block = rate / 100 * channels * 2;
                QVERIFY(!PixAudio::backpressure(false, 15 * block, rate, channels, 0));
                QVERIFY(PixAudio::backpressure(false, 16 * block, rate, channels, 0));
                QVERIFY(PixAudio::backpressure(true, 6 * block, rate, channels, 0));
                QVERIFY(!PixAudio::backpressure(true, 5 * block, rate, channels, 3));
                QVERIFY(PixAudio::backpressure(false, 0, rate, channels, 12));
                QVERIFY(PixAudio::backpressure(true, 0, rate, channels, 4));
            }
        }
    }

    void pixTimedBurst()
    {
        if (qEnvironmentVariableIsEmpty("TAMA_PIX_PYTHON")) QSKIP("Pix runtime required");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QFile worker(folder.filePath("burst.py"));
        QVERIFY(worker.open(QIODevice::WriteOnly));
        worker.write(R"py(
import struct,sys,time
def packet(k,t,b):
    return struct.pack('<cIQ',k,len(b)+8,t)+b
out = bytearray()
for i in range(16):
    out += packet(b'f', 40*i, bytes([i])*49152)
    out += packet(b'a', 40*i+20, bytes(960))
sys.stdout.buffer.write(out)
sys.stdout.buffer.flush()
time.sleep(3)
)py");
        worker.close();
        const auto oldWorker = qgetenv("TAMA_PIX_WORKER");
        qputenv("TAMA_PIX_WORKER", worker.fileName().toLocal8Bit());
        PixDevice pix(folder.path());
        pix.setVolume(0);
        QList<int> frames;
        QList<qint64> times;
        QElapsedTimer clock;
        clock.start();
        connect(&pix, &PixDevice::frameChanged, this, [&] {
            if (pix.image().isNull()) return;
            frames.append(qRed(pix.image().pixel(0,0)));
            times.append(clock.elapsed());
            if (frames.size() == 4) QTest::qSleep(200);
        });
        const bool ok = pix.start(worker.fileName());
        qputenv("TAMA_PIX_WORKER", oldWorker);
        QVERIFY(ok);
        QTRY_COMPARE_WITH_TIMEOUT(frames.size(), 16, 2800);
        qInfo() << "Pix frame times (ms)" << times;
        for (int i = 0; i < frames.size(); ++i) {
            QCOMPARE(frames[i], i);
            if (i) QVERIFY(times[i] - times[i-1] >= 30);
        }
        pix.stop();
        QTRY_VERIFY(!pix.running());
    }

    void pixRevisionLibrary()
    {
        const QString wave = qEnvironmentVariable("TAMA_TEST_PIX_WAVE");
        const QString party = qEnvironmentVariable("TAMA_TEST_PIX_PARTY");
        if (wave.isEmpty() || party.isEmpty()) QSKIP("Both Pix revisions required");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        {
            PixDevice pix(folder.path());
            pix.setVolume(0);
            for (const auto &rom : {wave, party}) {
                QVERIFY(pix.start(rom));
                QTRY_COMPARE_WITH_TIMEOUT(pix.firmware(), QFileInfo(rom).canonicalFilePath(), 20000);
                QCOMPARE(pix.libraryKey(), rom == wave ? QString("pix/wave2") : QString("pix/party"));
                QVERIFY(!pix.image().isNull());
                pix.savePreview();
                pix.stop();
                QTRY_VERIFY_WITH_TIMEOUT(!pix.running(), 10000);
            }
        }
        PixDevice reopened(folder.path());
        reopened.setVolume(0);
        QCOMPARE(reopened.profiles().size(), 2);
        QCOMPARE(reopened.libraryKey(), QString("pix/party"));
        QVERIFY(reopened.start(wave));
        QTRY_COMPARE_WITH_TIMEOUT(reopened.libraryKey(), QString("pix/wave2"), 20000);
        reopened.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.running(), 10000);
        QVERIFY(reopened.changeProfile("party", true));
        QCOMPARE(reopened.profiles().size(), 1);
        QCOMPARE(reopened.firmware(), QFileInfo(wave).canonicalFilePath());
        QVERIFY(QFileInfo::exists(wave) && QFileInfo::exists(party));
    }

    void pixLibraryNavigation()
    {
        const auto firmware = qEnvironmentVariable("TAMA_TEST_PIX_ROM");
        if (firmware.isEmpty()) QSKIP("Pix firmware probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto wakeSave = qEnvironmentVariable("TAMA_TEST_PIX_WAKE_SAVE");
        const auto photoDir = qEnvironmentVariable("TAMA_TEST_PIX_PHOTO_DIR");
        if (!wakeSave.isEmpty()) {
            const auto id = QCryptographicHash::hash(QFileInfo(firmware).canonicalFilePath().toUtf8(),
                                                     QCryptographicHash::Sha256).toHex();
            QVERIFY(QDir(folder.path()).mkdir("pix"));
            QVERIFY(QFile::copy(wakeSave, folder.filePath("pix/" + QString::fromLatin1(id) + ".tamasave")));
            if (!photoDir.isEmpty()) {
                Storage::configureApplicationClock(folder.filePath("clock"));
                QVERIFY(QFile::copy(wakeSave + ".rtc", folder.filePath("pix/" + QString::fromLatin1(id) + ".tamasave.rtc")));
            }
        }
        Controller app(folder.path());
        Digimon digimon(folder.path());
        PixDevice pix(folder.path());
        pix.setVolume(0);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("app", &app);
        engine.rootContext()->setContextProperty("digimon", &digimon);
        engine.rootContext()->setContextProperty("pix", &pix);
        engine.addImageProvider("digimon", new TestImage<Digimon>(digimon));
        engine.addImageProvider("lcd", new TestLcd(app));
        engine.addImageProvider("pix", new TestImage<PixDevice>(pix));
        engine.load(QUrl("qrc:/qml/Desktop.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *view = window->findChild<QObject *>("emulatorView");
        QVERIFY(view);
        QString idl;
        const auto idlPath = qEnvironmentVariable("TAMA_TEST_SWITCH_IDL");
        if (!idlPath.isEmpty()) {
            app.add(idlPath, "idl");
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("play"), 15000);
            idl = app.currentId();
            QVERIFY(!idl.isEmpty());
        }
        QVERIFY(QMetaObject::invokeMethod(view, "openPix", Q_ARG(QVariant, QVariant(firmware))));
        QTRY_COMPARE_WITH_TIMEOUT(pix.firmware(), QFileInfo(firmware).canonicalFilePath(), 20000);
        QVERIFY(!pix.image().isNull());
#ifdef Q_OS_WIN
        QCOMPARE(pix.cameraIndex(), -1);
#endif
        for (const auto &camera : pix.cameras()) {
            QVERIFY(!camera.toString().contains("Quest", Qt::CaseInsensitive));
            QVERIFY(!camera.toString().contains("Oculus", Qt::CaseInsensitive));
        }
        QCOMPARE(view->property("screen").toString(), QString("pix"));
        auto *pixView = window->findChild<QQuickItem *>("pixView");
        QVERIFY(pixView);
        const auto timings = qEnvironmentVariable("TAMA_TEST_PIX_DISPLAY_TIMINGS");
        if (!timings.isEmpty()) {
            // Offscreen software renderer. Sample changed LCD frames only,
            // independently of audio playback or the PCM packet count.
            QFile trace(timings);
            QVERIFY(trace.open(QIODevice::WriteOnly | QIODevice::Truncate));
            int previous = -1;
            QElapsedTimer elapsed;
            elapsed.start();
            const auto recording = connect(window, &QQuickWindow::frameSwapped, &pix, [&] {
                if (previous == pix.frameNumber()) return;
                previous = pix.frameNumber();
                const auto image = pix.image();
                const auto bytes = QByteArray::fromRawData(reinterpret_cast<const char *>(image.constBits()),
                                                          int(image.sizeInBytes()));
                trace.write(QByteArray::number(elapsed.nsecsElapsed()) + " " +
                            QByteArray::number(previous) + " " +
                            QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex() + "\n");
            }, Qt::QueuedConnection);
            QEventLoop loop;
            QTimer input;
            input.setTimerType(Qt::PreciseTimer);
            int presses = 0;
            connect(&input, &QTimer::timeout, &loop, [&] {
                if (presses == 60) loop.quit();
                else QTest::keyClick(window, presses++ % 2 ? Qt::Key_3 : Qt::Key_1);
            });
            QTimer::singleShot(6500, &loop, [&] { input.start(1000); });
            loop.exec();
            disconnect(recording);
            QVERIFY(trace.size() > 0);
            return;
        }
        auto *selector = pixView->findChild<QQuickItem *>("pixSourceSelector");
        QVERIFY(selector);
        QCOMPARE(selector->isVisible(), !pix.cameras().isEmpty());
        auto *pixLcd = pixView->findChild<QQuickItem *>("pixLcd");
        auto *pixPlate = pixView->findChild<QQuickItem *>("pixFaceplate");
        QVERIFY(pixLcd && pixPlate);
        QCOMPARE(pix.speedMultiplier(), 1);
        QTest::keyPress(window, Qt::Key_F6);
        QTRY_COMPARE(pix.speedMultiplier(), 30);
        QTest::keyRelease(window, Qt::Key_F6);
        QTRY_COMPARE(pix.speedMultiplier(), 1);
        app.deviceOption("fastForward", 0);
        QTRY_COMPARE(pix.speedMultiplier(), 0);
        app.deviceOption("fastForward", 1);
        QTRY_COMPARE(pix.speedMultiplier(), 1);
        if (qEnvironmentVariableIsSet("TAMA_TEST_PIX_LAYOUT")) {
            pixView->setProperty("displayMode", 1);
            QTRY_VERIFY(qAbs(pixLcd->width() - pixView->width()) < 1);
            QCOMPARE(pixLcd->height(), pixLcd->width());
            pixView->setProperty("displayMode", 2);
            const QDir plates(":/tama/faceplates");
            const auto files = plates.entryList({"*.png"}, QDir::Files);
            QVERIFY(!files.isEmpty());
            for (const auto &file : files) {
                pixView->setProperty("plateSource", QUrl("qrc:/tama/faceplates/" + file));
                QTRY_VERIFY(pixPlate->parentItem()->property("framed").toBool());
                const QRectF screen(pixLcd->x(), pixLcd->y(), pixLcd->width(), pixLcd->height());
                const auto x = pixPlate->width() / 2042, y = pixPlate->height() / 1926;
                QVERIFY(screen.contains(QRectF(pixPlate->x() + 433*x, pixPlate->y() + 383*y,
                                               1168*x, 1214*y)));
                QVERIFY(pixPlate->x() >= 0 && pixPlate->y() >= 0);
            }
            qInfo() << "Pix faceplates checked" << files.size();
        }
        if (!photoDir.isEmpty()) {
            pix.setVolume(70);
            pix.setKeepDisplayOn(false);
            auto *photo = pixView->findChild<QQuickItem *>("pixShutter");
            QVERIFY(photo && photo->isVisible());
            int i = 0;
            auto snapshot = [&] {
                pix.image().save(photoDir + "/" + QString::number(i++) + ".png");
            };
            QTest::qWait(9500);
            snapshot();
            for (int key : {1,1,1,1,1,1,1,2,2,2}) {
                QTest::keyClick(window, Qt::Key_0 + key);
                QTest::qWait(2600);
                snapshot();
            }
            QTest::qWait(6500);
            snapshot();
            for (bool keyboard : {true,false}) {
                QSignalSpy changes(&pix, &PixDevice::frameChanged);
                if (keyboard) QTest::keyClick(window, Qt::Key_Space);
                else {
                    const auto center = photo->mapToScene(QPointF(photo->width()/2, photo->height()/2)).toPoint();
                    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, center);
                    QTest::qWait(350);
                    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, center);
                }
                for (int j = 0; j < 20; ++j) {
                    QTest::qWait(1000);
                    snapshot();
                }
                qInfo() << "photo frames" << keyboard << changes.size();
                QVERIFY(changes.size() > 5);
            }
            return;
        }
        if (!wakeSave.isEmpty()) {
            auto lit = [&pix] {
                const auto image = pix.image().convertToFormat(QImage::Format_RGB888);
                return !image.isNull() && std::any_of(image.constBits(), image.constBits() + image.sizeInBytes(),
                                                      [](uchar value) { return value != 0; });
            };
            QTest::qWait(15000);
            QVERIFY(lit());
            QTRY_VERIFY_WITH_TIMEOUT(!lit(), 150000);
            QTest::qWait(2000);
            QTest::keyClick(window, Qt::Key_2);
            QTest::qWait(4000);
            QVERIFY(!lit());
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_VERIFY_WITH_TIMEOUT(lit(), 15000);
            QTest::qWait(7500);
            QVERIFY(lit());
        }
        auto *pads = pixView->findChild<QQuickItem *>("pixTouchButtons");
        QVERIFY(pads);
        QSignalSpy taps(pads, SIGNAL(levelMaskChanged()));
        QSignalSpy swipes(pads, SIGNAL(swiped(int)));
        QVERIFY(taps.isValid() && swipes.isValid());
        auto *surface = pixView->findChild<QQuickItem *>("pixGestureSurface");
        QVERIFY(surface && surface->isEnabled());
        for (const int x : {int(surface->width()/2), 8}) {
            const auto start = surface->mapToScene(QPointF(x, surface->height()/4)).toPoint();
            const auto end = start + QPoint(3, 70);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(window, end);
            QTRY_COMPARE_WITH_TIMEOUT(swipes.size(), 1, 200);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
            QCOMPARE(swipes.size(), 1);
            QCOMPARE(swipes.takeFirst().at(0).toInt(), 2);
            QVERIFY(taps.isEmpty());
        }
        const auto diameter = pads->property("diameter").toReal();
        const auto pitch = pads->property("pitch").toReal();
        const auto arc = pads->property("arc").toReal();
        const auto padCenter = [&](int index) {
            return pads->mapToScene(QPointF(index * pitch + (diameter + 12) / 2,
                                      (index == 1 ? arc : 0) + (diameter + 12) / 2)).toPoint();
        };
        for (int pad = 0; pad < 3; ++pad) {
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, padCenter(pad));
            QCOMPARE(pads->property("levelMask").toInt(), 1 << pad);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, padCenter(pad));
            QTRY_COMPARE_WITH_TIMEOUT(pads->property("levelMask").toInt(), 0, 300);
            QCOMPARE(taps.size(), 2);
            taps.clear();
        }
        for (bool right : {true, false}) {
            const auto start = padCenter(right ? 0 : 2);
            const auto finish = padCenter(right ? 2 : 0);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(window, start + QPoint(right ? 8 : -8, 0));
            QVERIFY(swipes.isEmpty());
            QTest::mouseMove(window, finish);
            QTRY_COMPARE_WITH_TIMEOUT(swipes.size(), 1, 200);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, finish);
            QCOMPARE(swipes.size(), 1);
            QCOMPARE(swipes.takeFirst().at(0).toInt(), int(right));
            QCOMPARE(pads->property("levelMask").toInt(), 0);
        }
        for (int dy : {-48, 48}) {
            const auto start = padCenter(1);
            const auto finish = start + QPoint(0, dy);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(window, finish);
            QTRY_COMPARE_WITH_TIMEOUT(swipes.size(), 1, 200);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, finish);
            QCOMPARE(swipes.size(), 1);
            QCOMPARE(swipes.takeFirst().at(0).toInt(), 2);
            QCOMPARE(pads->property("levelMask").toInt(), 0);
        }
        QVERIFY(pixView->setProperty("dpadShutter", true));
        pixView->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Left);
        QTest::keyClick(window, Qt::Key_Right);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(swipes.size(), 4);
        for (int direction : {0, 1, 2, 2})
            QCOMPARE(swipes.takeFirst().at(0).toInt(), direction);
        for (const auto &binding : {qMakePair(Qt::Key_1, 1), qMakePair(Qt::Key_2, 2),
                                    qMakePair(Qt::Key_3, 4), qMakePair(Qt::Key_Select, 8),
                                    qMakePair(Qt::Key_Return, 8), qMakePair(Qt::Key_Enter, 8)}) {
            QVariant bit;
            QVERIFY(QMetaObject::invokeMethod(pixView, "keyBit", Q_RETURN_ARG(QVariant, bit),
                                              Q_ARG(QVariant, QVariant(int(binding.first)))));
            QCOMPARE(bit.toInt(), binding.second);
        }
        auto *photo = pixView->findChild<QQuickItem *>("pixShutter");
        auto *left = window->findChild<QQuickItem *>("backSoftKey");
        auto *right = window->findChild<QQuickItem *>("menuSoftKey");
        QVERIFY(photo && photo->isVisible() && left && right);
        const auto uiPath = qEnvironmentVariable("TAMA_TEST_PIX_UI");
        if (!uiPath.isEmpty()) {
            QTest::qWait(7500);
            auto grab = qobject_cast<QQuickItem *>(view)->grabToImage();
            QVERIFY(grab);
            QTRY_VERIFY(!grab->image().isNull());
            QVERIFY(grab->image().save(uiPath));
        }
        const auto center = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width()/2, item->height()/2)).toPoint();
        };
        QCOMPARE(center(photo).x(), window->width()/2);
        QCOMPARE(photo->size(), QSizeF(96, 44));
        QCOMPARE(left->size(), QSizeF(84, 66));
        QCOMPARE(right->size(), left->size());
        auto *deviceTitle = pixView->findChild<QQuickItem *>("deviceTitle");
        QVERIFY(deviceTitle);
        QCOMPARE(deviceTitle->property("font").value<QFont>().pixelSize(), 22);
        QCOMPARE(center(deviceTitle).x(), window->width()/2);
        QCOMPARE(center(photo).y(), center(left).y());
        QCOMPARE(center(left).y(), center(right).y());
        QVERIFY(center(left).x() < center(photo).x() && center(photo).x() < center(right).x());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(right));
        QTRY_COMPARE(view->property("screen").toString(), QString("menu"));
        // Qt 5 QTest's ASCII conversion asserts on phone context keys.
        const auto softKey = [window](int key) {
            for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
                QKeyEvent event(type, key, Qt::NoModifier);
                QCoreApplication::sendEvent(window, &event);
            }
        };
        softKey(Qt::Key_Context1);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        const auto snapshot = [view](const QString &name) {
            const auto directory = qEnvironmentVariable("TAMA_TEST_NAV_UI");
            if (directory.isEmpty()) return;
            QTest::qWait(350);
            auto grab = qobject_cast<QQuickItem *>(view)->grabToImage();
            QVERIFY(grab);
            QTRY_VERIFY(!grab->image().isNull());
            QVERIFY(grab->image().save(QDir(directory).filePath(name + ".png")));
        };
        softKey(Qt::Key_Context2);
        auto *menuList = window->findChild<QQuickItem *>("menuList");
        QVERIFY(menuList);
        softKey(Qt::Key_Down);
        QCOMPARE(menuList->property("currentIndex").toInt(), 1);
        snapshot("menu");
        softKey(Qt::Key_Up);
        QCOMPARE(menuList->property("currentIndex").toInt(), 0);
        softKey(Qt::Key_Select);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(left));
        QTRY_COMPARE(view->property("screen").toString(), QString("library"));
        auto *tiles = window->findChild<QQuickItem *>("vPetLibraryGrid");
        QVERIFY(tiles);
        if (tiles->property("count").toInt() > 1) {
            softKey(Qt::Key_Right);
            QCOMPARE(tiles->property("currentIndex").toInt(), 1);
            softKey(Qt::Key_Up);
            QCOMPARE(tiles->property("currentIndex").toInt(), 1);
            softKey(Qt::Key_Left);
            QCOMPARE(tiles->property("currentIndex").toInt(), 0);
        }
        snapshot("library");
        softKey(Qt::Key_Context2);
        QTRY_COMPARE(view->property("screen").toString(), QString("libraryMenu"));
        softKey(Qt::Key_Back);
        QTRY_COMPARE(view->property("screen").toString(), QString("library"));
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        QTest::keyClick(window, Qt::Key_F2);
        QTRY_COMPARE(view->property("screen").toString(), QString("menu"));
        softKey(Qt::Key_Menu);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(view->property("screen").toString(), QString("menu"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(view->property("screen").toString(), QString("library"));
        QVERIFY(pix.preview().isLocalFile());
        softKey(Qt::Key_Select);
        QTRY_COMPARE(view->property("screen").toString(), QString("pix"));
        const auto classics = qEnvironmentVariable("TAMA_TEST_CLASSIC_ROMS");
        if (!classics.isEmpty() && wakeSave.isEmpty()) {
            QSignalSpy restarts(&pix, &PixDevice::sessionReady);
            QTest::qWait(7500);
            for (const bool pause : {false, true}) {
                if (pause) pix.togglePause();
                QTest::keyClick(window, Qt::Key_F1);
                QTRY_COMPARE(view->property("screen").toString(), QString("library"));
                const auto archive = pause ? QString() : QDir(classics).filePath("digimon.zip");
                QVERIFY(QMetaObject::invokeMethod(view, "openDigimon",
                    Q_ARG(QVariant, QVariant("digimon")), Q_ARG(QVariant, QVariant(archive)),
                    Q_ARG(QVariant, QVariant())));
                QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
                QVERIFY(pix.running() && pix.parked() && digimon.running());
                QTest::qWait(500);
                const auto savedFrame = pix.frameNumber();
                QTest::qWait(1800);
                QCOMPARE(pix.frameNumber(), savedFrame);
                QTest::keyClick(window, Qt::Key_F1);
                QTRY_COMPARE(view->property("screen").toString(), QString("library"));
                QVERIFY(QMetaObject::invokeMethod(view, "openPix", Q_ARG(QVariant, QVariant(pix.firmware()))));
                QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("pix"), 15000);
                QVERIFY(pix.running() && !pix.parked() && !digimon.running());
                QCOMPARE(app.property("lastPet").toString(), QString("pix/default"));
                QCOMPARE(pix.isPaused(), pause);
                if (pause) {
                    QTest::qWait(250);
                    QCOMPARE(pix.frameNumber(), savedFrame);
                    pix.togglePause();
                } else {
                    QTRY_VERIFY_WITH_TIMEOUT(pix.property("catchUpSeconds").toInt() > 0, 4000);
                    auto *player = window->findChild<QQuickItem *>("pixView");
                    QVERIFY(player);
                    auto *overlay = player->findChild<QQuickItem *>("catchUpOverlay");
                    auto *display = player->findChild<QQuickItem *>("pixLcd");
                    QVERIFY(overlay && display && overlay->isVisible());
                    QCOMPARE(overlay->size(), display->size());
                    QCOMPARE(overlay->property("color").value<QColor>().alpha(), QColor::fromRgbF(0, 0, 0, 0.7).alpha());
                    QVERIFY(!player->findChild<QQuickItem *>("pixShutter")->isEnabled());
                    QVERIFY(!player->findChild<QQuickItem *>("pixTouchButtons")->isEnabled());
                    QTest::keyPress(window, Qt::Key_Space);
                    QCOMPARE(player->property("held").toInt(), 0);
                    QTest::keyRelease(window, Qt::Key_Space);
                    QTest::keyClick(window, Qt::Key_1);
                    QCOMPARE(player->property("held").toInt(), 0);
                    const auto path = qEnvironmentVariable("TAMA_TEST_CATCHUP_UI");
                    if (!path.isEmpty()) {
                        auto grab = qobject_cast<QQuickItem *>(view)->grabToImage();
                        QVERIFY(grab);
                        QTRY_VERIFY(!grab->image().isNull());
                        QVERIFY(grab->image().save(path));
                    }
                    QTest::keyClick(window, Qt::Key_F2);
                    QCOMPARE(view->property("screen").toString(), QString("menu"));
                    QTest::keyClick(window, Qt::Key_F1);
                    QCOMPARE(view->property("screen").toString(), QString("pix"));
                    QTRY_COMPARE_WITH_TIMEOUT(pix.property("catchUpSeconds").toInt(), 0, 15000);
                }
                QCOMPARE(restarts.count(), 0);
                QVERIFY(!pix.image().isNull());
            }
        }
        if (!idl.isEmpty()) {
            QSignalSpy restarted(&pix, &PixDevice::sessionReady);
            QTest::keyClick(window, Qt::Key_F1);
            QVERIFY(QMetaObject::invokeMethod(view, "openTama", Q_ARG(QVariant, QVariant(idl))));
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("play"), 15000);
            QVERIFY(pix.parked() && pix.running());
            QTest::qWait(2500);
            QTest::keyClick(window, Qt::Key_F1);
            QTRY_COMPARE(view->property("screen").toString(), QString("library"));
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("pix"), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(pix.property("catchUpSeconds").toInt() > 0, 4000);
            QTRY_COMPARE_WITH_TIMEOUT(pix.property("catchUpSeconds").toInt(), 0, 15000);
            QVERIFY(!pix.parked() && pix.running());
            QCOMPARE(restarted.count(), 0);
        }
        pix.togglePause();
        QVERIFY(pix.isPaused());
        QTest::qWait(150);
        const auto pausedFrame = pix.frameNumber();
        QTest::qWait(250);
        QCOMPARE(pix.frameNumber(), pausedFrame);
        pix.save();
        QTRY_VERIFY_WITH_TIMEOUT(!QDir(folder.filePath("pix")).entryList({"*.rtc"}, QDir::Files).isEmpty(), 5000);
        pix.togglePause();
        QVERIFY(!pix.isPaused());
        QTest::keyClick(window, Qt::Key_Left);
        QTest::keyClick(window, Qt::Key_Right);
        pix.stop();
        QTRY_VERIFY(!pix.running());
        PixDevice reopened(folder.path());
        QCOMPARE(reopened.firmware(), QFileInfo(firmware).canonicalFilePath());
        QTest::qWait(1500);
        QVERIFY(reopened.start(firmware));
        QTRY_VERIFY_WITH_TIMEOUT(reopened.property("catchUpSeconds").toInt() > 0, 10000);
        QVERIFY(reopened.image().isNull());
        QTRY_COMPARE_WITH_TIMEOUT(reopened.property("catchUpSeconds").toInt(), 0, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!reopened.image().isNull(), 10000);
        reopened.stop();
        QTRY_VERIFY(!reopened.running());
        QVERIFY(reopened.changeLibraryEntry(true));
        QVERIFY(reopened.firmware().isEmpty());
        QVERIFY(QFileInfo::exists(firmware));
    }

    void pixNativeFailureRecovery()
    {
        if (qEnvironmentVariableIsEmpty("TAMA_TEST_PIX_PYTHON")) QSKIP("Pix worker probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QFile worker(folder.filePath("worker.py"));
        QVERIFY(worker.open(QIODevice::WriteOnly));
        worker.write(R"py(
import struct
import sys
import time
frame = bytes(128 * 128 * 3)
sys.stdout.buffer.write(struct.pack("<cI", b"F", len(frame)) + frame)
sys.stdout.buffer.flush()
time.sleep(0.25)
sys.exit(3)
)py");
        worker.close();
        const auto oldWorker = qgetenv("TAMA_PIX_WORKER");
        const auto oldPython = qgetenv("TAMA_PIX_PYTHON");
        qputenv("TAMA_PIX_WORKER", worker.fileName().toLocal8Bit());
        qputenv("TAMA_PIX_PYTHON", qgetenv("TAMA_TEST_PIX_PYTHON"));
        PixDevice pix(folder.path());
        QSignalSpy sessions(&pix, &PixDevice::sessionReady);
        const bool started = pix.start(worker.fileName());
        QTRY_COMPARE_WITH_TIMEOUT(sessions.size(), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!pix.running(), 5000);
        qputenv("TAMA_PIX_WORKER", oldWorker);
        qputenv("TAMA_PIX_PYTHON", oldPython);
        QVERIFY(started);
        QCOMPARE(sessions.size(), 2);
        QVERIFY(!pix.status().isEmpty());
    }

    void nativeColorSession()
    {
        const auto roms = QString::fromLocal8Bit(qgetenv("TAMA_TEST_COLOR_ROMS"));
        if (roms.isEmpty()) QSKIP("Digimon Color ROM probe disabled");
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Digimon app(folder.path());
        QSignalSpy frames(&app, &Digimon::frameChanged);
        app.start("digicolr", QDir(roms).filePath("digicolr.zip"));
        QVERIFY2(app.running(), qPrintable(app.property("notice").toString()));
        QVERIFY(app.hasFirmware("digicolr"));
        QCOMPARE(app.image().size(), QSize(96, 96));
        QTRY_VERIFY_WITH_TIMEOUT(frames.count() >= 2, 10000);
        for (int mask : {4, 1, 2, 4}) {
            const int before = frames.count();
            app.buttons(mask);
            app.buttons(0);
            QTRY_VERIFY_WITH_TIMEOUT(frames.count() > before, 4000);
            QTest::qWait(180);
        }
        app.togglePause();
        QVERIFY(app.property("paused").toBool());
        const auto save = folder.filePath("digimon/digicolr/gpce4.tamasave");
        app.save();
        QVERIFY(QFileInfo(save).size() > 0);
        app.stop();
        QTest::qWait(1200);
        app.start("digicolr");
        QVERIFY2(app.running(), qPrintable(app.property("notice").toString()));
        QVERIFY(app.property("catchUpSeconds").toInt() > 0);
        QTRY_COMPARE_WITH_TIMEOUT(app.property("catchUpSeconds").toInt(), 0, 10000);
        QVERIFY(app.running());
        app.stop();
        QVERIFY(app.resetState("digicolr"));
        QVERIFY(!QFileInfo::exists(save));
    }

    void colorStartupAudio()
    {
        if (qEnvironmentVariableIsEmpty("TAMA_TEST_AUDIO_LATENCY")) QSKIP("Audio probe disabled");
        const auto roms = QString::fromLocal8Bit(qgetenv("TAMA_TEST_COLOR_ROMS"));
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Digimon app(folder.path());
        app.setVolume(70);
        app.start("digicolr", QDir(roms).filePath("digicolr.zip"));
        QTRY_VERIFY_WITH_TIMEOUT(app.running(), 15000);
        QTest::qWait(2200);
        app.stop();
        QTRY_VERIFY(!app.busy());
    }

    void classicAudioLatency()
    {
        if (qEnvironmentVariableIsEmpty("TAMA_TEST_AUDIO_LATENCY")) QSKIP("Audio latency probe disabled");
        const auto roms = QString::fromLocal8Bit(qgetenv("TAMA_TEST_CLASSIC_ROMS"));
        QVERIFY(!roms.isEmpty());
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        Digimon app(folder.path());
        app.setVolume(100);
        app.start("digimon", QDir(roms).filePath("digimon.zip"));
        QTRY_VERIFY_WITH_TIMEOUT(app.running(), 15000);
        app.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!app.busy(), 12000);
        QFile state(folder.filePath("digimon/digimon/p1.tamasave"));
        QVERIFY(state.open(QIODevice::ReadWrite));
        QVERIFY(state.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-4), QFileDevice::FileModificationTime));
        state.close();
        app.start("digimon");
        QTRY_VERIFY_WITH_TIMEOUT(app.property("catchUpSeconds").toInt() > 0, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(app.running(), 15000);
        QTest::qWait(1200);
        app.buttons(2);
        QTest::qWait(120);
        app.buttons(0);
        QTest::qWait(600);
        app.stop();
        QTRY_VERIFY(!app.busy());
    }
    void profileAndView()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        constexpr int Vector = 0x400000;
        QByteArray rom(Vector + 4096, 0);
        rom[Vector] = 8;
        rom[Vector + 2] = char(0x40);
        rom[Vector + 3] = 2;
        rom[Vector + 9] = 0x1e;
        const QString path = folder.filePath("synthetic.bin");
        QVERIFY(Storage::write(path, rom));
        QString id;
        {
            Controller app(folder.path());
            Digimon digimon(folder.path());
            app.option("mute", true);
            app.setActive(true);

            QQmlApplicationEngine engine;
            engine.rootContext()->setContextProperty("app", &app);
            engine.rootContext()->setContextProperty("digimon", &digimon);
            engine.addImageProvider("lcd", new TestLcd(app));
            engine.load(QUrl("qrc:/qml/Desktop.qml"));
            QCOMPARE(engine.rootObjects().size(), 1);
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            auto *view = window->findChild<QObject *>("emulatorView");
            auto *lcd = window->findChild<QObject *>("lcdImage");
            QVERIFY(view && lcd);
            QCOMPARE(view->property("backdrop").toInt(), 0);
            QVariant backdropName;
            QVERIFY(QMetaObject::invokeMethod(view, "backdropName", Q_RETURN_ARG(QVariant, backdropName),
                                             Q_ARG(QVariant, QVariant(0))));
            QCOMPARE(backdropName.toString(), QString("Default"));
            for (int i = 0; i < 8; ++i)
                QCOMPARE(QImage(QString(":/digimon/backgrounds/%1.png").arg(i)).size(), QSize(100, 95));
            QVERIFY(!view->property("deviceActive").toBool());
            QSignalSpy opened(&app, &Controller::sessionOpened);
            app.add(path, "idl");
            QTRY_COMPARE(opened.size(), 1);
            QTRY_COMPARE(view->property("screen").toString(), QString("play"));
            QVERIFY(view->property("deviceActive").toBool());
            QCOMPARE(app.property("lastPet").toString(), "tama/" + app.currentId());
            app.option("mode", 0);
            view->setProperty("pixelRatio", 1);
            QTRY_COMPARE(lcd->property("width").toInt(), 128);
            QCOMPARE(lcd->property("height").toInt(), 128);
            QCOMPARE(lcd->property("x").toInt(), 176);
            view->setProperty("pixelRatio", 1.25);
            QTRY_COMPARE(lcd->property("width").toDouble(), 102.4);
            view->setProperty("pixelRatio", 1);
            window->resize(960, 1280);
            QTRY_COMPARE(view->property("scale").toDouble(), 2.0);
            window->resize(600, 480);
            QTRY_COMPARE(view->property("scale").toDouble(), 0.75);
            window->resize(480, 640);
            QTRY_COMPARE(view->property("scale").toDouble(), 1.0);
            app.option("mode", 1);
            QTRY_VERIFY(lcd->property("width").toInt() > 128);
            const double fittedPixels = std::floor(128 * lcd->property("fit").toDouble() + 0.00001);
            QCOMPARE(lcd->property("width").toDouble() * lcd->property("dpr").toDouble(), fittedPixels);
            QTest::keyClick(window, Qt::Key_F1);
            QTRY_COMPARE(view->property("screen").toString(), QString("library"));
            QTest::keyClick(window, Qt::Key_F1);
            QTRY_COMPARE(view->property("screen").toString(), QString("play"));
            QTest::keyClick(window, Qt::Key_Asterisk);
            QTRY_COMPARE(view->property("screen").toString(), QString("menu"));
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(view->property("screen").toString(), QString("play"));
            QTest::keyPress(window, Qt::Key_1);
            QTest::keyPress(window, Qt::Key_2);
            QCOMPARE(view->property("keyboard").toInt(), 3);
            app.setDisplayOn(false);
            QCOMPARE(view->property("keyboard").toInt(), 0);
            app.setDisplayOn(true);
            QTest::keyRelease(window, Qt::Key_1);
            QTest::keyRelease(window, Qt::Key_2);
            QCOMPARE(view->property("keyboard").toInt(), 0);
            QTest::keyClick(window, Qt::Key_NumberSign);
            QCOMPARE(app.options().value("mode").toInt(), 2);
            auto *faceplate = window->findChild<QQuickItem *>("displayFaceplate");
            QVERIFY(faceplate);
            QTRY_VERIFY(faceplate->property("framed").toBool());
            QVERIFY(faceplate->width() > lcd->property("width").toDouble());
            QVERIFY(faceplate->x() >= 0);
            QVERIFY(faceplate->x() + faceplate->width() <= view->property("width").toDouble());

            QCOMPARE(app.profiles().size(), 1);
            id = app.profiles().first().toMap().value("id").toString();
            app.rename(id, "Test iD L");
            QCOMPARE(app.profiles().first().toMap().value("name").toString(), QString("Test iD L"));
            const auto checkpoint = folder.filePath(id + "/game.tamasave");
            app.save();
            QTRY_VERIFY(QFileInfo::exists(checkpoint));
            app.save();
            QTRY_VERIFY(QFileInfo::exists(checkpoint + ".bak"));
            app.exportSave(folder.filePath("export.tamasave"));
            QTRY_VERIFY(QFileInfo::exists(folder.filePath("export.tamasave")));
            app.importSave(folder.filePath("export.tamasave"));
            QTRY_VERIFY(!QDir(folder.filePath(id)).entryList({"*.previous"}).isEmpty());
            QSignalSpy quit(view, SIGNAL(quitRequested()));
            QTest::keyClick(window, Qt::Key_Escape);
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(view->property("screen").toString(), QString("library"));
            QVERIFY(QMetaObject::invokeMethod(view, "openLibraryMenu", Q_ARG(QVariant, QVariant(0))));
            QTest::keyClick(window, Qt::Key_Up);
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(quit.size(), 1);
            QTRY_VERIFY(!window->isVisible());
        }
        const auto checkpoint = folder.filePath(id + "/game.tamasave");
        QVERIFY(Storage::write(checkpoint, "corrupt"));
        Controller reopened(folder.path());
        QCOMPARE(reopened.options().value("mode").toInt(), 2);
        QSignalSpy opened(&reopened, &Controller::sessionOpened);
        QTRY_COMPARE(opened.size(), 1);
        QVERIFY(reopened.property("notice").toString().contains("Backup loaded"));
        QCOMPARE(reopened.profiles().first().toMap().value("id").toString(), id);
        reopened.add(path, "idl");
        QTRY_COMPARE(opened.size(), 2);
        QCOMPARE(reopened.options().value("mode").toInt(), 1);
        QCOMPARE(reopened.profiles().size(), 2);
        const QString second = reopened.profiles().last().toMap().value("id").toString();
        QVERIFY(second != id);
        const auto initial = Storage::read(folder.filePath(second + "/game.tamasave"), 16 * 1024 * 1024);
        QByteArray flash, state;
        qint64 stamp = 0;
        double pending = 0;
        QVERIFY(Storage::unpack(initial, QCryptographicHash::hash(rom, QCryptographicHash::Sha256),
                                0x800000, flash, state, stamp, pending));
        QCOMPARE(flash.mid(0xe000, 8192), QByteArray(8192, char(0xff)));
        QCOMPARE(flash.left(0xe000), rom.left(0xe000));
        QCOMPARE(flash.mid(0x10000, rom.size()-0x10000), rom.mid(0x10000));
        QCOMPARE(Storage::read(path, rom.size()), rom);
        reopened.save();
        QTRY_VERIFY(QFileInfo::exists(folder.filePath(second + "/game.tamasave")));
        reopened.remove(second);
        reopened.remove(id);
        QCOMPARE(reopened.profiles().size(), 0);
        QVERIFY(!QFileInfo::exists(folder.filePath(id)));
    }
};

QTEST_MAIN(Smoke)
#include "qt_smoke.moc"





