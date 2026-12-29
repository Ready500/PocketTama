#include "storage.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QFile>
#include <QImage>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QVector>
#include <QSaveFile>
#include <cmath>
#include <algorithm>

namespace {
QMutex clockMutex;
QString clockPath;
QVector<QPair<qint64, qint64>> activeRanges;
qint64 activeSince = 0;
qint64 migrationTime = 0;
}

void Storage::configureApplicationClock(const QString &path)
{
    QMutexLocker lock(&clockMutex);
    clockPath = path;
    migrationTime = QDateTime::currentMSecsSinceEpoch();
    QByteArray bytes = read(path, 8 * 1024 * 1024);
    QDataStream stream(bytes);
    qint64 origin = 0;
    QVector<QPair<qint64, qint64>> ranges;
    stream >> origin >> ranges;
    if (stream.status() == QDataStream::Ok && origin > 0) {
        migrationTime = origin;
        activeRanges = ranges;
    }
}

void Storage::flushApplicationClock()
{
    QMutexLocker lock(&clockMutex);
    if (clockPath.isEmpty()) return;
    auto ranges = activeRanges;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (activeSince > 0 && now > activeSince) ranges.append({activeSince, now});
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream << migrationTime << ranges;
    write(clockPath, bytes);
}

void Storage::setApplicationClockRunning(bool running)
{
    {
        QMutexLocker lock(&clockMutex);
        if (running == (activeSince > 0)) return;
        const auto now = QDateTime::currentMSecsSinceEpoch();
        if (running) activeSince = now;
        else {
            if (now > activeSince) activeRanges.append({activeSince, now});
            activeSince = 0;
        }
    }
    flushApplicationClock();
}

double Storage::applicationDebt(qint64 now, qint64 saved, double pending)
{
    QMutexLocker lock(&clockMutex);
    if (clockPath.isEmpty()) return restoreDebt(now, saved, pending);
    if (saved <= 0) return 0;
    const auto start = std::max(saved, migrationTime);
    qint64 elapsed = 0;
    for (const auto &range : activeRanges)
        elapsed += std::max<qint64>(0, std::min(now, range.second) - std::max(start, range.first));
    if (activeSince > 0) elapsed += std::max<qint64>(0, now - std::max(start, activeSince));
    return std::min(MaxPending, (saved >= migrationTime ? pending : 0) + elapsed / 1000.0);
}

qint64 Storage::replayTimestamp(qint64 start, qint64 milliseconds)
{
    QMutexLocker lock(&clockMutex);
    if (clockPath.isEmpty()) return start + milliseconds;
    start = std::max(start, migrationTime);
    for (const auto &range : activeRanges) {
        if (range.second <= start) continue;
        const auto first = std::max(start, range.first);
        const auto length = range.second - first;
        if (milliseconds <= length) return first + milliseconds;
        milliseconds -= length;
    }
    if (activeSince > 0) return std::max(start, activeSince) + milliseconds;
    return QDateTime::currentMSecsSinceEpoch();
}

double Storage::restoreDebt(qint64 now, qint64 saved, double pending)
{
    const qint64 elapsed = now > saved && saved > 0 ? now - saved : 0;
    return std::min(MaxPending, pending + elapsed / 1000.0);
}

QByteArray Storage::read(const QString &path, qint64 limit)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return {};
    const QByteArray bytes = file.read(limit + 1);
    return bytes.size() == file.size() && bytes.size() <= limit ? bytes : QByteArray();
}

bool Storage::write(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

// Treat transparent LCD pixels as the light backing used by the library.
// A sleeping display must not replace the last usable preview.
static bool hasPreviewContent(const QImage &image)
{
    int lo = 255, hi = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            const int light = qAlpha(pixel) < 32 ? 196 : qGray(pixel);
            lo = qMin(lo, light);
            hi = qMax(hi, light);
            if (hi - lo >= 18) return true;
        }
    }
    return false;
}

QUrl Storage::previewUrl(const QString &path)
{
    if (!QFile::exists(path) || !hasPreviewContent(QImage(path))) return {};
    return QUrl::fromLocalFile(path);
}

void Storage::writePreview(const QString &path, const QImage &image)
{
    if (image.isNull()) return;
    const auto thumbnail = image.scaled(192, 192, Qt::KeepAspectRatio, Qt::FastTransformation);
    if (!hasPreviewContent(thumbnail)) return;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return;
    if (thumbnail.save(&file, "PNG")) file.commit();
}

QByteArray Storage::snapshot(const QByteArray &romId, const QByteArray &flash,
                             const QByteArray &state, qint64 utc, double pending)
{
    QByteArray result("TAMASF01", 8);
    QDataStream stream(&result, QIODevice::Append | QIODevice::WriteOnly);
    stream << utc << pending;
    result.append(romId).append(flash).append(state);
    return result + QCryptographicHash::hash(result, QCryptographicHash::Sha256);
}

bool Storage::unpack(const QByteArray &bytes, const QByteArray &romId, int flashSize,
                     QByteArray &flash, QByteArray &state, qint64 &utc, double &pending)
{
    constexpr int Header = 8 + 8 + 8 + 32;
    constexpr int Digest = 32;
    if (bytes.size() <= Header + flashSize + Digest || !bytes.startsWith("TAMASF01") ||
        bytes.mid(24, 32) != romId ||
        QCryptographicHash::hash(bytes.left(bytes.size() - Digest), QCryptographicHash::Sha256)
            != bytes.right(Digest))
        return false;
    QDataStream stream(bytes.mid(8, 16));
    stream >> utc >> pending;
    if (stream.status() != QDataStream::Ok || utc <= 0 ||
        !std::isfinite(pending) || pending < 0 || pending > MaxPending)
        return false;
    flash = bytes.mid(Header, flashSize);
    state = bytes.mid(Header + flashSize, bytes.size() - Header - flashSize - Digest);
    return true;
}

