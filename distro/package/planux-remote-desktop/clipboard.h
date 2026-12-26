#pragma once
#include <QtEndian>
#include <QImage>
#include <QBuffer>
#include <QImageReader>

using Formats=QHash<QString,QByteArray>;
static constexpr quint32 clipLimit=32u*1024*1024;
class RemoteFiles {
    static QByteArray bitmap(const QByteArray &data,const char *type) {
        QBuffer in; in.setData(data); in.open(QIODevice::ReadOnly);
        QImageReader reader(&in,type);
        const QSize sz=reader.size();
        if (!sz.isValid() || qint64(sz.width())*sz.height()>8192*1024) return {};
        auto image=reader.read();
        if (image.isNull()) return {};
        QBuffer out; out.open(QIODevice::WriteOnly);
        bool dib=qstrcmp(type,"bmp")!=0;
        if (!image.save(&out,dib?"BMP":"PNG") || out.size()>clipLimit) return {};
        return out.data().mid(dib?14:0);
    }
public:
    Formats decode(char tag,const QByteArray &data) {
        if (tag=='I') {
            if (data.size()<40 || qFromLittleEndian<quint32>(data.constData())!=40) return {};
            const auto compression=qFromLittleEndian<quint32>(data.constData()+16);
            auto bits=qFromLittleEndian<quint16>(data.constData()+14);
            if ((bits!=24 && bits!=32) || (compression && (compression!=3 || bits!=32))) return {};
            // Windows emits BI_BITFIELDS with three DWORD masks after BITMAPINFOHEADER.
            const int offset=compression==3 ? 52 : 40;
            if (data.size()<offset) return {};
            QByteArray bmp(14,0); bmp[0]='B'; bmp[1]='M';
            qToLittleEndian<quint32>(data.size()+14,bmp.data()+2);
            qToLittleEndian<quint32>(offset+14,bmp.data()+10);
            auto png=bitmap(bmp+data,"bmp");
            if (!png.isEmpty()) return {{"image/png",png}};
            return {};
        }
        return {};
    }

    static std::pair<char,QByteArray> encode(const Formats &formats) {
        const bool png=formats.contains("image/png");
        auto dib=bitmap(formats.value(png?"image/png":"image/jpeg"),png?"png":"jpeg");
        return {dib.isEmpty()?char(0):'I',dib};
    }
};
