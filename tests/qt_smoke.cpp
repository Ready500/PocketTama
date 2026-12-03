#include "controller.h"
#include "digimon.h"
#include "storage.h"
#include <QDir>
#include <QDateTime>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickItem>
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

class Smoke : public QObject
{
    Q_OBJECT
private slots:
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
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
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
            const auto savePath = folder.filePath("digimon/" + id + "/sta/" + id + "/auto.sta");
            QImage colorSavedFrame;
            if (id == "digicolr") {
                app.save();
                QTRY_VERIFY(QFileInfo(savePath).size() > 0);
                colorSavedFrame = app.image();
            }
            if (app.monochrome()) {
#ifdef Q_OS_WIN
                // The Lua reader can hold the file open without delete sharing.
                const auto input = QDir::toNativeSeparators(folder.filePath("digimon/" + id + "/buttons"));
                const HANDLE reader = CreateFileW(reinterpret_cast<LPCWSTR>(input.utf16()), GENERIC_READ,
                                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                QVERIFY(reader != INVALID_HANDLE_VALUE);
                for (int mask : {1, 0, 2, 0, 4, 0}) {
                    app.buttons(mask);
                    QTest::qWait(40);
                }
                CloseHandle(reader);
                QVERIFY(app.running());
                QVERIFY(app.property("notice").toString().isEmpty());
#endif
                app.save();
                QTRY_VERIFY(QFileInfo::exists(folder.filePath("digimon/" + id + "/sta/" + id + "/auto.sta")));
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
                QVERIFY(QFileInfo::exists(folder.filePath("digimon/" + id + "/sta/" + id + "/auto.sta")));
            for (int restart = 0; restart < 2; ++restart) {
                started.clear();
                app.start(id);
                QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 20000);
                QCOMPARE(app.image().size(), id == "digicolr" ? QSize(96, 96) : QSize(320, 310));
                if (id == "digicolr") QTRY_COMPARE_WITH_TIMEOUT(app.image(), colorSavedFrame, 5000);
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
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
            QVERIFY(!controller.property("loaded").toBool());
            QCOMPARE(controller.property("lastPet").toString(), QString("digimon/digimon"));
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(app.running());
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(view->property("screen").toString(), QString("backdrops"));
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(controller.options().value("digimonBackdrop").toInt(), 1);
            QTRY_COMPARE(app.volume(), 0);
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(controller.options().value("lcdShadow").toBool(), false);
            QCOMPARE(controller.optionsFor("digimon/digimonv2").value("lcdShadow").toBool(), true);
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            for (int i = 0; i < 5; ++i) QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(app.volume(), 70);
            QVERIFY(QMetaObject::invokeMethod(view, "go", Q_ARG(QVariant, QVariant("deviceSettings"))));
            for (int i = 0; i < 6; ++i) QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(app.volume(), 80);
            QCOMPARE(controller.optionsFor("digimon/digimonv2").value("volume").toInt(), 70);
            app.testSound();
            const auto audioNotice = app.property("notice").toString();
            QVERIFY(audioNotice == "Playing a test tone." || audioNotice.startsWith("No usable audio output."));
            if (audioNotice == "Playing a test tone.") QTest::qWait(550);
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
                                         Q_ARG(QVariant, QVariant(QString()))));
        QTRY_COMPARE_WITH_TIMEOUT(view->property("screen").toString(), QString("digimonPlay"), 20000);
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
        QVERIFY(!QFileInfo::exists(folder.filePath("digimon/digimon/sta/digimon/auto.sta")));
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
                        Q_ARG(QVariant, QVariant(QDir(roms).filePath(id + ".zip")))));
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
            const QString save = folder.filePath("digimon/" + id + "/sta/" + id + "/auto.sta");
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
        QTRY_COMPARE_WITH_TIMEOUT(app.property("backlog").toInt(), 0, 30000);
        qInfo() << "60 seconds of Tamagotchi catch-up completed in" << elapsed.elapsed() << "ms";
    }

    void catchUpMatchesNormalSpeed()
    {
        const QString directory = QString::fromLocal8Bit(qgetenv("TAMA_TEST_FIRMWARE_DIR"));
        if (directory.isEmpty()) QSKIP("Firmware comparison disabled");
        const QMap<QString, QString> models{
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
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < 3600; ++i) QVERIFY(tama_frame(normal.get(), 0));
            const auto normalMs = timer.restart();
            for (int i = 0; i < 600; ++i) QVERIFY(tama_catchup_frames(fast.get(), 6));
            qInfo() << model.key() << "normal/optimized time (ms)" << normalMs << timer.elapsed();
            QCOMPARE(fast->core.pc, normal->core.pc);
            QCOMPARE(fast->core.cycles, normal->core.cycles);
            QCOMPARE(fast->core.rtc_seconds_counted, normal->core.rtc_seconds_counted);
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
            const auto statePath = "digimon/" + id + (id == "connectionv3" ? "/connection.sta" : "/sta/" + id + "/auto.sta");
            QFile state(folder.filePath(statePath));
            QVERIFY(state.open(QIODevice::ReadWrite));
            const auto oldTime = QDateTime::currentDateTimeUtc().addSecs(-5);
            QVERIFY(state.setFileTime(oldTime, QFileDevice::FileModificationTime));
            state.close();
            int peak = 0;
            const auto watch = connect(&app, &Digimon::changed, &app, [&] {
                peak = qMax(peak, app.property("catchUpSeconds").toInt());
            });
            app.start(id);
            QTRY_VERIFY_WITH_TIMEOUT(peak >= 4, 10000);
            if (id == "digicolr") {
                QTRY_VERIFY_WITH_TIMEOUT(app.property("catchUpSeconds").toInt() <= 3, 15000);
                QVERIFY(app.property("catchUpSeconds").toInt() > 0);
                app.stop();
                QTRY_VERIFY_WITH_TIMEOUT(!app.busy(), 12000);
                const QDir saves(QFileInfo(state.fileName()).absolutePath());
                const auto checkpoints = saves.entryList({"replay-*.sta"}, QDir::Files);
                QCOMPARE(checkpoints.size(), 1);
                QVERIFY(checkpoints.first().mid(7, checkpoints.first().size() - 11).toLongLong()
                        > oldTime.toMSecsSinceEpoch() + 1000);
                QCOMPARE(QFileInfo(state.fileName()).lastModified().toMSecsSinceEpoch(), oldTime.toMSecsSinceEpoch());
                app.start(id);
            }
            QTRY_COMPARE_WITH_TIMEOUT(app.property("catchUpSeconds").toInt(), 0, 30000);
            QTRY_VERIFY_WITH_TIMEOUT(app.running(), 12000);
            QTRY_VERIFY(QFileInfo(state.fileName()).lastModified() > oldTime.addSecs(2));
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
        QFile state(folder.filePath("digimon/digimon/sta/digimon/auto.sta"));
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
        qInfo() << "TEST_TONE_MS" << QDateTime::currentMSecsSinceEpoch();
        app.testSound();
        QCOMPARE(app.property("notice").toString(), QString("Playing a test tone."));
        QTest::qWait(800);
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
        QVERIFY(!QFileInfo::exists(folder.filePath(second + "/game.tamasave")));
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





