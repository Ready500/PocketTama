#pragma once
#include <QByteArray>
#include <QString>
#include <QUrl>

class QImage;

namespace Storage {
constexpr double MaxPending = 30 * 86400;
void configureApplicationClock(const QString &path);
void setApplicationClockRunning(bool running);
void flushApplicationClock();
double applicationDebt(qint64 now, qint64 saved, double pending = 0);
qint64 replayTimestamp(qint64 start, qint64 milliseconds);
double restoreDebt(qint64 now, qint64 saved, double pending = 0);
QByteArray read(const QString &path, qint64 limit);
void writePreview(const QString &path, const QImage &image);
QUrl previewUrl(const QString &path);
bool write(const QString &path, const QByteArray &bytes);
QByteArray snapshot(const QByteArray &romId, const QByteArray &flash,
                    const QByteArray &state, qint64 utc, double pending = 0);
bool unpack(const QByteArray &bytes, const QByteArray &romId, int flashSize,
            QByteArray &flash, QByteArray &state, qint64 &utc, double &pending);
}

