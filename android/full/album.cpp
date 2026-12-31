// SPDX-License-Identifier: GPL-3.0-or-later
#include <QBuffer>
#include <QImageReader>
#include <QImage>

// Called synchronously by the Pix worker. No GUI objects or timing callbacks.
extern "C" Q_DECL_EXPORT int pix_album_decode(const char *data, int length,
                                             uchar *p, int capacity, int *dimensions)
{
    if (!data || !p || !dimensions || length < 4 || length > 1024*1024+4096) return 0;
    QByteArray encoded=QByteArray::fromRawData(data,length);
    QBuffer buffer(&encoded);
    if (!buffer.open(QIODevice::ReadOnly)) return 0;
    QImageReader reader(&buffer,"jpeg");
    reader.setAutoDetectImageFormat(false);
    const QSize size=reader.size();
    if (size.width()<2 || size.width()>640 || size.width()%2 ||
        size.height()<1 || size.height()>480) return 0;
    const int bytes=size.width()*size.height()*2;
    if (capacity<bytes) return 0;
    const QImage img=reader.read().convertToFormat(QImage::Format_RGB32);
    if (img.isNull() || img.size()!=size) return 0;
    for(int y=0;y<img.height();y++){
        auto row=reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for(int x=0;x<img.width();x+=2){
            int u=0,v=0;
            for(int i=0;i<2;i++){
                auto c=row[x+i];int r=qRed(c),g=qGreen(c),b=qBlue(c);
                p[i*2]=16+((66*r+129*g+25*b+128)>>8);
                u+=-38*r-74*g+112*b;v+=112*r-94*g-18*b;
            }
            p[1]=128+((u+256)>>9);p[3]=128+((v+256)>>9);p+=4;
        }
    }
    dimensions[0]=img.width();
    dimensions[1]=img.height();
    return bytes;
}
