#pragma once
#include <QByteArray>
#include <QImage>

namespace DigimonLcd {
constexpr int Side = 96;
constexpr int RowBytes = Side * 2;
constexpr int FrameBytes = Side * RowBytes;
const QByteArray FramePrefix("DMC RGB565 ");
const QByteArray RowsPrefix("DMC ROWS ");
const QByteArray TimingPrefix("DMC TIMING ");
const QByteArray Black("DMC BLACK");
const QByteArray Keep("DMC KEEP");

inline void decodeRow(QImage &image, int y, const uchar *source)
{
    auto *target = reinterpret_cast<QRgb *>(image.scanLine(y));
    for (int x = 0; x < Side; ++x) {
        const unsigned pixel = (unsigned(source[2 * x]) << 8) | source[2 * x + 1];
        target[x] = qRgb((pixel >> 11) << 3, ((pixel >> 5) & 63) << 2, (pixel & 31) << 3);
    }
}

inline bool updateLcd(const QByteArray &line, QImage &image)
{
    if (line == Black) {
        image = QImage(Side, Side, QImage::Format_RGB32);
        image.fill(Qt::black);
        return true;
    }
    if (line.startsWith(FramePrefix)) {
        if (line.size() != FramePrefix.size() + FrameBytes * 2) return false;
        const QByteArray bytes = QByteArray::fromHex(line.mid(FramePrefix.size()));
        if (bytes.size() != FrameBytes) return false;
        image = QImage(Side, Side, QImage::Format_RGB32);
        const auto *source = reinterpret_cast<const uchar *>(bytes.constData());
        for (int y = 0; y < Side; ++y) decodeRow(image, y, source + y * RowBytes);
        return true;
    }
    constexpr int RecordBytes = RowBytes + 1;
    const int length = line.size() - RowsPrefix.size();
    if (image.isNull() || length <= 0 || length % (RecordBytes * 2) || length >= Side * RecordBytes * 2)
        return false;
    const QByteArray bytes = QByteArray::fromHex(line.mid(RowsPrefix.size()));
    if (bytes.size() * 2 != length) return false;
    const auto *source = reinterpret_cast<const uchar *>(bytes.constData());
    int lastRow = -1;
    for (int i = 0; i < bytes.size(); i += RecordBytes) {
        const int row = source[i];
        if (row <= lastRow || row >= Side) return false;
        lastRow = row;
    }
    for (int i = 0; i < bytes.size(); i += RecordBytes) decodeRow(image, source[i], source + i + 1);
    return true;
}

}
