#include "pixcamera.h"

#include <QImage>
#include <QVideoSurfaceFormat>
#include <chrono>

namespace {
constexpr int Width = 320;
constexpr int Height = 240;

struct Yuv {
    int y, u, v;
};

Yuv fromRgb(QRgb color)
{
    const int r = qRed(color), g = qGreen(color), b = qBlue(color);
    return {(66*r + 129*g + 25*b + 128)/256 + 16,
            ((-38*r - 74*g + 112*b + 128) >> 8) + 128,
            ((112*r - 94*g - 18*b + 128) >> 8) + 128};
}
}

QList<QVideoFrame::PixelFormat> PixCameraSurface::supportedPixelFormats(
    QAbstractVideoBuffer::HandleType handle) const
{
    using V = QVideoFrame;
    if (handle != QAbstractVideoBuffer::NoHandle)
        return {};
    return {V::Format_NV12, V::Format_NV21, V::Format_YUV420P, V::Format_YV12,
            V::Format_YUYV, V::Format_UYVY, V::Format_RGB32, V::Format_ARGB32,
            V::Format_RGB24, V::Format_RGB565, V::Format_BGR24, V::Format_Jpeg};
}

// Native Callback sources both supply landscape 320x240 YUYV. Rotate
// and crop in one pass, rebuilding horizontal chroma pairs after rotation.
QByteArray PixCameraSurface::packDirect(const char *data, int lens)
{
    const bool clockwise = callbackRotation(lens) == 90;
    constexpr int crop = Height * Height / Width;
    QByteArray result(Width * Height * 2, Qt::Uninitialized);
    auto *out = reinterpret_cast<uchar *>(result.data());
    const auto *src = reinterpret_cast<const uchar *>(data);
    for (int y = 0; y < Height; ++y) {
        const int col = (Width - crop) / 2 + y * crop / Height;
        const int x = clockwise ? col : Width - 1 - col;
        const auto *pair = src + (x & ~1) * 2;
        const int luma = (x & 1) * 2;
        for (int i = 0; i < Width; i += 2) {
            const int a = i * Height / Width, b = (i + 1) * Height / Width;
            const auto *p = pair + (clockwise ? Height - 1 - a : a) * Width * 2;
            const auto *q = pair + (clockwise ? Height - 1 - b : b) * Width * 2;
            *out++ = p[luma];
            *out++ = (p[1] + q[1] + 1) / 2;
            *out++ = q[luma];
            *out++ = (p[3] + q[3] + 1) / 2;
        }
    }
    return result;
}

QByteArray PixCameraSurface::mirrorYuyv(const QByteArray &frame)
{
    if (frame.size() != Width * Height * 2) return {};
    QByteArray result(frame.size(), Qt::Uninitialized);
    auto *out = result.data();
    for (int y = 0; y < Height; ++y) {
        const char *row = frame.constData() + y * Width * 2;
        // Reverse pairs and swap luma within each pair. U and V stay in order.
        for (int i = Width * 2 - 4; i >= 0; i -= 4) {
            *out++ = row[i+2];
            *out++ = row[i+1];
            *out++ = row[i];
            *out++ = row[i+3];
        }
    }
    return result;
}

bool PixCameraSurface::present(const QVideoFrame &frame)
{
    using namespace std::chrono;
    const qint64 now = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    if (now < nextFrame.load())
        return true;
    nextFrame.store(now + 66);
    const int frameGeneration = generation.load();
    const QByteArray output = pack(frame, rotation.load(),
        surfaceFormat().scanLineDirection() == QVideoSurfaceFormat::BottomToTop);
    if (!output.isEmpty())
        emit pixels(output, frameGeneration);
    return !output.isEmpty();
}

QByteArray PixCameraSurface::pack(QVideoFrame frame, int angle, bool bottomUp)
{
    using V = QVideoFrame;
    if (!frame.isValid() || !frame.map(QAbstractVideoBuffer::ReadOnly))
        return {};
    const auto format = frame.pixelFormat();
    const auto imageFormat = V::imageFormatFromPixelFormat(format);
    const auto *base = frame.bits(0);
    const int stride = frame.bytesPerLine(0);
    QImage rgb;
    if (format == V::Format_Jpeg)
        rgb = QImage::fromData(base, frame.mappedBytes(), "JPEG");
    else if (imageFormat != QImage::Format_Invalid)
        rgb = QImage(base, frame.width(), frame.height(), stride, imageFormat);
    else if (format == V::Format_BGR24)
        rgb = QImage(base, frame.width(), frame.height(), stride, QImage::Format_RGB888).rgbSwapped();

    const bool twoPlane = format == V::Format_NV12 || format == V::Format_NV21;
    const bool threePlane = format == V::Format_YUV420P || format == V::Format_YV12;
    const bool packed = format == V::Format_YUYV || format == V::Format_UYVY;
    const int width = rgb.isNull() ? frame.width() : rgb.width();
    const int height = rgb.isNull() ? frame.height() : rgb.height();
    if (width <= 0 || height <= 0 || (rgb.isNull() &&
        ((!packed && !twoPlane && !threePlane) || width % 2 ||
         stride < width * (packed ? 2 : 1) ||
         ((twoPlane || threePlane) && (height % 2 ||
           frame.planeCount() < (twoPlane ? 2 : 3) ||
           frame.bytesPerLine(1) < (twoPlane ? width : width / 2) ||
           (threePlane && frame.bytesPerLine(2) < width / 2)))))) {
        frame.unmap();
        return {};
    }

    const int rotation = (angle % 360 + 360) % 360;
    const bool sideways = rotation == 90 || rotation == 270;
    const int portraitWidth = sideways ? height : width;
    const int portraitHeight = sideways ? width : height;
    const int cropWidth = qMin(portraitWidth, portraitHeight * Width / Height);
    const int cropHeight = qMin(portraitHeight, portraitWidth * Height / Width);
    const int left = (portraitWidth - cropWidth) / 2;
    const int top = (portraitHeight - cropHeight) / 2;
    const auto sample = [&](int px, int py) -> Yuv {
        const int a = left + px * cropWidth / Width;
        const int b = top + py * cropHeight / Height;
        int x = a, y = b;
        switch (rotation) {
        case 90: x = b; y = height - 1 - a; break;
        case 180: x = width - 1 - a; y = height - 1 - b; break;
        case 270: x = width - 1 - b; y = a; break;
        }
        if (bottomUp)
            y = height - 1 - y;
        if (!rgb.isNull())
            return fromRgb(rgb.pixel(x, y));
        if (packed) {
            const auto *pair = base + y*stride + (x & ~1)*2;
            if (format == V::Format_YUYV)
                return {pair[(x & 1)*2], pair[1], pair[3]};
            return {pair[(x & 1)*2+1], pair[0], pair[2]};
        }
        const int luma = base[y*stride+x];
        const auto *chroma = frame.bits(1) + y/2*frame.bytesPerLine(1);
        if (twoPlane) {
            const int even = x & ~1;
            const bool vu = format == V::Format_NV21;
            return {luma, chroma[even+vu], chroma[even+!vu]};
        }
        const int first = chroma[x/2];
        const int second = frame.bits(2)[y/2*frame.bytesPerLine(2)+x/2];
        return format == V::Format_YV12 ? Yuv{luma, second, first} : Yuv{luma, first, second};
    };

    QByteArray result(Width*Height*2, Qt::Uninitialized);
    char *output = result.data();
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; x += 2) {
            const Yuv first = sample(x, y), second = sample(x + 1, y);
            *output++ = char(first.y);
            *output++ = char((first.u + second.u + 1)/2);
            *output++ = char(second.y);
            *output++ = char((first.v + second.v + 1)/2);
        }
    }
    rgb = QImage();
    frame.unmap();
    return result;
}
