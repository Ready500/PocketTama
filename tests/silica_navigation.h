#pragma once
#include <QEventLoop>
#include <QTimer>
#include <QQmlExpression>
#include <QQmlComponent>
#include "pixcamera.h"
#include <QQuickItem>
#include <QQuickView>
#include <QKeyEvent>
#include "controller.h"

// Call instead of showFullScreen in the SDK probe, using an isolated data root.
static int checkSilicaNavigation(QQuickView *window, Controller &app)
{
    auto root = window->rootObject();
    auto ui = root ? root->findChild<QQuickItem *>("emulatorView") : nullptr;
    if (!ui || !ui->property("nativeMenus").toBool()) return 20;
    auto eval = [](QObject *item, const QString &source) {
        QQmlExpression expression(qmlContext(item), item, source);
        const auto result = expression.evaluate();
        if (expression.hasError()) qWarning() << expression.error();
        return result;
    };
    const auto send = [&](int key, int scan = 0, bool held = false) {
        for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, key, Qt::NoModifier, scan, 900 + scan, 0);
            QCoreApplication::sendEvent(window, &event);
            if (held && type == QEvent::KeyPress) {
                QKeyEvent repeat(type, key, Qt::NoModifier, scan, 900 + scan, 0, QString(), true);
                QCoreApplication::sendEvent(window, &repeat);
            }
        }
        QCoreApplication::processEvents();
        return ui->property("screen").toString();
    };
    ui->forceActiveFocus();
    const auto keys = app.options().value("bindings").toList();
    if (keys.at(7).toInt() != 16777313 || keys.at(8).toInt() != 16777436) return 21;
    if (send(Qt::Key_F1) != "library" || send(Qt::Key_F2) != "library") return 22;
    if (send(16777436, 147, true) != "libraryMenu" || send(16842752, 361) != "new" ||
        send(Qt::Key_Down) != "new" || send(Qt::Key_Return) != "colorTama" ||
        send(Qt::Key_Back) != "new" || send(Qt::Key_Back) != "libraryMenu" ||
        send(Qt::Key_Back) != "library") return 23;
    if (send(Qt::Key_Context2) != "libraryMenu" || send(Qt::Key_Down) != "libraryMenu" ||
        send(Qt::Key_Enter) != "settings" || send(Qt::Key_Select) != "keyTest") return 24;
    auto panel = ui->findChild<QQuickItem *>("callbackKeyTest");
    if (!panel || !app.keyTestActive()) return 25;
    if (send(Qt::Key_unknown, 161, true) != "keyTest" || send(Qt::Key_Back, 162) != "keyTest") return 26;
    qInfo() << "Key history" << eval(panel, "JSON.stringify(history.get(0))");
    if (!eval(panel, "history.count === 2 && history.get(0).scan === 161 && history.get(0).vk === 1061 && history.get(0).qt === 33554431 && history.get(0).repeats === 1 && !history.get(0).held").toBool()) return 27;
    QMetaObject::invokeMethod(panel, "done");
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    if (app.keyTestActive() || send(Qt::Key_Down) != "settings" || send(Qt::Key_Select) != "softKeys") return 28;
    if (send(Qt::Key_unknown, 161, true) != "softKeys" || send(Qt::Key_unknown, 162) != "settings" ||
        send(Qt::Key_unknown, 161) != "libraryMenu" || send(Qt::Key_unknown, 161) != "library" ||
        send(Qt::Key_unknown, 162) != "libraryMenu") return 29;
    app.resetBindings();
    eval(ui, "go('about')");
    if (send(Qt::Key_Down) != "about" || send(Qt::Key_Back) != "settings") return 30;
    eval(ui, "edit('export', 'Test')");
    if (send(Qt::Key_Back) != "files") return 31;
    eval(ui, "go('library')");
    app.setProperty("backlog", 18000);
    app.setProperty("backlog", 9000);
    if (ui->property("progressPercent").toInt() != 50) return 35;
    if (send(16777436, 147) != "libraryMenu" || send(16777313, 166) != "library" ||
        ui->property("progressPercent").toInt() != 50) return 36;
    app.setProperty("backlog", 0);
    if (ui->property("replayTotal").toInt() != 0) return 37;
    QQmlComponent camera(window->engine(), QUrl("qrc:/qml/SailfishCamera.qml"));
    if (!camera.isReady()) { qWarning() << camera.errors(); return 38; }
    QImage red(320, 240, QImage::Format_RGB32);
    red.fill(Qt::red);
    auto image = PixCameraSurface::pack(QVideoFrame(red), 90, false);
    if (image.size() != 153600 || image.left(4).toHex() != "525a52f0") return 39;
    for (int pass = 0; pass < 2; ++pass) {
        eval(ui, "go('pix')");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto player = ui->findChild<QQuickItem *>("pixView");
        if (!player) return 40;
        auto pads = player->findChild<QQuickItem *>("pixTouchButtons");
        if (!pads || !pads->property("contactLevels").toBool()) return 108;
        auto contact = pads->findChild<QQuickItem *>("petContacts");
        if (!contact) return 109;
        const auto level = [&]() { return player->property("padLevels").toInt(); };
        const auto advance = []() {
            QEventLoop loop;
            QTimer::singleShot(180, &loop, &QEventLoop::quit);
            loop.exec();
        };
        eval(contact, "begin([{pointId:42,x:20,y:25}])");
        if (level()!=1) return 110;
        eval(contact, "finish([{pointId:42,x:20,y:25}])");
        if (level()!=1) return 111;
        advance();
        if (level()) return 112;
        eval(contact, "begin([{pointId:1,x:20,y:25},{pointId:5,x:width/2,y:35},{pointId:9,x:width-20,y:25}])");
        if (level()!=7) return 113;
        advance();
        eval(contact, "move([{pointId:1,x:110,y:25}]); finish([{pointId:5,x:width/2,y:35}])");
        if (level()!=5 || contact->property("swipeSent").toBool()) return 114;
        eval(contact, "finish([{pointId:9,x:width-20,y:25}])");
        if (level()!=1) return 115;
        eval(contact, "finish([{pointId:1,x:110,y:25}])");
        if (level()) return 116;
        eval(contact, "begin([{pointId:21,x:20,y:25},{pointId:23,x:22,y:28}])");
        advance();
        eval(contact, "finish([{pointId:21,x:20,y:25}])");
        if (level()!=1) return 117;
        eval(contact, "resetContacts(); begin([{pointId:8,x:20,y:25}]); move([{pointId:8,x:65,y:25}])");
        if (level() || !contact->property("swipeSent").toBool()) return 118;
        eval(contact, "resetContacts()");
        qInfo() << "Pix multitouch and swipe OK";
        const auto press = [&](int key, bool down) {
            QKeyEvent e(down ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &e);
            return player->property("held").toInt();
        };
        if (press(Qt::Key_1,true)!=1 || press(Qt::Key_2,true)!=3) return 119;
        QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_3, Qt::NoModifier);
        shortcut.ignore();
        QCoreApplication::sendEvent(window, &shortcut);
        if (!shortcut.isAccepted() || press(Qt::Key_3,true)!=7) return 120;
        for (int extra : {Qt::Key_Home, Qt::Key_Back, Qt::Key_Escape, Qt::Key_Close})
            if (send(extra)!="pix") return 121;
        if (press(Qt::Key_2,false)!=5 || press(Qt::Key_1,false)!=4 ||
            press(Qt::Key_3,false)!=0 || ui->property("screen").toString()!="pix") return 122;
        qInfo() << "Pix 1+2+3 shortcut and navigation guards OK";
        for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent key(type, 16842752, Qt::NoModifier, 361, 65376, 0);
            QCoreApplication::sendEvent(window, &key);
            if (player->property("held").toInt() != (type == QEvent::KeyPress ? 8 : 0)) return 41;
        }
        if (send(16777436, 147) != "menu") return 42;
    }
    qInfo() << "Camera QML, YUYV, 50% progress, Pix OK shutter and MenuKB OK";
    eval(ui, "go('library')");
    auto grid = ui->findChild<QQuickItem *>("vPetLibraryGrid");
    if (!grid) return 32;
    QVariantList tiles;
    for (int i = 0; i < 7; ++i)
        tiles.append(QVariantMap{{"name", "Tamagotchi Connection V3"}, {"preview", ""},
                                 {"pet", i % 2 ? "digimon/digicolr" : "pix/default"}});
    grid->setProperty("model", tiles);
    grid->setProperty("currentIndex", 0);
    const int cols = grid->property("columnsPerRow").toInt();
    if (cols != 2 || grid->property("cellHeight").toReal() * 2 > grid->height()) return 45;
    qInfo() << "Grid" << grid->width() << grid->height() << cols << grid->property("count") << grid->property("currentIndex") << window->activeFocusItem();
    qInfo() << send(Qt::Key_Right) << grid->property("currentIndex") << grid->property("count");
    qInfo() << send(Qt::Key_Down) << grid->property("currentIndex") << grid->property("count");
    if (grid->property("currentIndex").toInt() != cols + (cols > 1 ? 1 : 0)) return 33;
    send(Qt::Key_Up);
    send(Qt::Key_Left);
    if (grid->property("currentIndex").toInt() != 0) return 34;
    qInfo() << "Silica navigation, key test and raw scan binding OK";
    return 0;
}
