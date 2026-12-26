#include <QCoreApplication>
#include <QImage>
#include <QtEndian>
#include <fcntl.h>
#include <memory>
#include <cassert>
#include "../package/planux-remote-desktop/clipboard.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    RemoteFiles bridge;
    // CF_DIB from Windows, BI_BITFIELDS, one BGRA pixel after three masks.
    QByteArray dib(56,0);
    auto set=[&](int at,quint32 value){ qToLittleEndian(value,dib.data()+at); };
    set(0,40);set(4,1);set(8,1);set(12,0x200001);set(16,3);
    set(40,0xff0000);set(44,0xff00);set(48,0xff);set(52,0xffcb3228);
    assert(bridge.decode('I',dib.left(51)).isEmpty());
    auto image=bridge.decode('I',dib);
    assert(QImage::fromData(image.value("image/png")).pixelColor(0,0)==QColor(203,50,40));
    auto [tag,bytes]=RemoteFiles::encode(image);
    assert(tag=='I' && !bridge.decode(tag,bytes).isEmpty());
    set(8,0x7fffffff);
    assert(bridge.decode('I',dib).isEmpty());

    puts("RDP Windows bitmap and PNG passed");
}
