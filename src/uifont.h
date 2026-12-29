#pragma once

#include <QFontDatabase>
#include <QGuiApplication>

inline void setInterfaceFont()
{
    auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#ifdef Q_OS_WIN
    font.setFamily(QStringLiteral("Segoe UI"));
#endif
    font.setPixelSize(16);
    QGuiApplication::setFont(font);
}
