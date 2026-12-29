#pragma once

#include <QAbstractVideoSurface>
#include <atomic>

class PixCameraSurface : public QAbstractVideoSurface
{
    Q_OBJECT
public:
    using QAbstractVideoSurface::QAbstractVideoSurface;
    QList<QVideoFrame::PixelFormat> supportedPixelFormats(
        QAbstractVideoBuffer::HandleType handle = QAbstractVideoBuffer::NoHandle) const override;
    bool present(const QVideoFrame &frame) override;
    void setRotation(int degrees) { rotation.store(degrees); }
    void reset() { ++generation; nextFrame.store(0); }
    int currentGeneration() const { return generation.load(); }
    static QByteArray pack(QVideoFrame frame, int degrees, bool bottomUp);
    static int callbackRotation(int lens) { return lens == 1 ? 270 : 90; }
    static QByteArray packDirect(const char *data, int lens);
    static QByteArray mirrorYuyv(const QByteArray &frame);

signals:
    void pixels(const QByteArray &frame, int generation);

private:
    std::atomic<int> rotation{0};
    std::atomic<int> generation{0};
    std::atomic<qint64> nextFrame{0};
};
