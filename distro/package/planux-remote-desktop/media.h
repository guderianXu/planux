// Private to display.cpp. The peer only receives this socket after the
// compositor has verified the seat and the broker's authenticated connection.
#include <QProcess>
#include <QRegion>
#include <QPainter>
#include <QtEndian>
#include <QMimeData>
#include <sys/mman.h>
#include <fcntl.h>

#include "clipboard.h"
static QPointer<QObject> clipOwner;
static std::function<void(const Formats &)> publish;
static std::function<void(const Formats &)> copySelection;
static std::function<bool(QImage,std::function<void(QImage)>)> directCapture;

static std::function<QRegion(qint64,qint64)> frameChanges;

// Optional, compositor GUI thread only. A non-empty result is the union of
// actual output damage from the staged RGB cache key to the delivered key.
// An absent provider, any missed frame or unknown region requires a full copy.
extern "C" Q_DECL_EXPORT void planux_remote_changes_v1(decltype(frameChanges) fn)
{
    frameChanges=std::move(fn);
}

extern "C" Q_DECL_EXPORT void planux_remote_direct_v1(decltype(directCapture) fn)
{
    directCapture=std::move(fn);
}
extern "C" Q_DECL_EXPORT void planux_remote_clipboard_v2(QObject *owner, decltype(publish) fn)
{
    clipOwner=owner;
    publish=std::move(fn);
}
extern "C" Q_DECL_EXPORT void planux_remote_selection_v2(const Formats &formats)
{
    if (copySelection) copySelection(formats);
}

class Media final : public QObject {
    QLocalSocket channel;
    QProcess audio;
    QProcess mic;
    QProcess fileWorker;
    quint32 generation=0;
    QByteArray fileMessages;
    int workerFd=-1;
    RemoteFiles files;
    std::function<bool()> active;
    QByteArray incoming, pendingAudio;
    bool clipEnabled=false;
    bool exclusive;
    static constexpr size_t frameCapacity=4096u*2160u*4u;
    std::shared_ptr<void> storage;
    unsigned slot=0;
    bool pair=false;
    qint64 stagedKey=0;
    QSize stagedSize;
    QSize scaledFrom;
    bool directFailed=false;
    void startFiles() {
        if (workerFd<0) return;
        const int fd=workerFd;
        fileWorker.setChildProcessModifier([fd] {
            if (fcntl(fd,F_SETFD,0)<0) _exit(127);
        });
        connect(&fileWorker,&QProcess::started,this,[this] {
            if (workerFd>=0) { close(workerFd); workerFd=-1; }
        });
        connect(&fileWorker,&QProcess::readyReadStandardOutput,this,[this] {
            fileMessages+=fileWorker.readAllStandardOutput();
            while (fileMessages.size()>=5) {
                quint32 n=qFromLittleEndian<quint32>(fileMessages.constData()+1);
                if (n>clipLimit || !active()) { fileWorker.kill(); return; }
                if (fileMessages.size()<5+n) break;
                char tag=fileMessages[0];
                auto data=fileMessages.mid(5,n);
                fileMessages.remove(0,5+n);
                if (tag=='U' && clipOwner && clipEnabled) publish({{"text/uri-list",data}});
                if (tag=='L' && n>=8 && qFromLittleEndian<quint32>(data.constData())==generation)
                    packet('L',data);
                if (tag=='!') qWarning("RDP unsupported file selection");
            }
        });
        fileWorker.start(QStringLiteral("/usr/libexec/planux-rdp-files"),{QString::number(fd)});
    }
    void offerFiles(const QByteArray &urls) {
        ++generation;
        if (fileWorker.state()==QProcess::NotRunning || urls.size()>clipLimit) return;
        char header[8];
        qToLittleEndian<quint32>(generation,header);
        qToLittleEndian<quint32>(urls.size(),header+4);
        fileWorker.write(header,8);
        if (!urls.isEmpty()) fileWorker.write(urls);
    }
    uchar *pixels() const { return static_cast<uchar *>(storage.get())+slot*frameCapacity; }
    void packet(char tag, const QByteArray &data) {
        if (!active() || !channel.isOpen()) return;
        if (channel.bytesToWrite() > (tag=='A' ? 24000 : 1048576)) return;
        const quint32 length=qToLittleEndian(quint32(data.size()));
        channel.write(&tag,1);
        channel.write(reinterpret_cast<const char *>(&length),4);
        channel.write(data);
    }
    void process() {
        incoming+=channel.readAll();
        while (incoming.size()>=5) {
            const quint32 n=qFromLittleEndian<quint32>(incoming.constData()+1);
            if (!active() || n>clipLimit) { channel.abort(); return; }
            if (incoming.size()<n+5) return;
            const char tag=incoming[0];
            if (tag=='A' && !n && audio.state()==QProcess::NotRunning) {
                audio.start(QStringLiteral("/usr/libexec/planux-rdp-audio"),
                    {exclusive ? QStringLiteral("exclusive") : QStringLiteral("shared")});
            } else if (tag=='E' && !n && clipOwner && !clipEnabled) {
                clipEnabled=true;
                startFiles();
            } else if (tag=='M' && n && n<=32768 && !(n%4)) {
                if (mic.state()==QProcess::NotRunning)
                    mic.start(QStringLiteral("/usr/libexec/planux-rdp-mic"),QStringList());
                if (mic.bytesToWrite()<32768) mic.write(incoming.constData()+5,n);
            } else if (tag=='C' && clipOwner && clipEnabled && !(n&1) && n<=1048576) {
                QString text(n/2,Qt::Uninitialized);
                if (n) qFromLittleEndian<quint16>(incoming.constData()+5,n/2,text.data());
                if (!text.contains(QChar::Null)) {
                    const auto bytes=text.replace(QStringLiteral("\r\n"),QStringLiteral("\n")).toUtf8();
                    publish({{"text/plain",bytes},{"text/plain;charset=utf-8",bytes}});
                }
            } else if (clipOwner && clipEnabled && tag=='I') {
                auto formats=files.decode(tag,incoming.mid(5,n));
                if (!formats.isEmpty()) publish(formats);
            }
            incoming.remove(0,n+5);
        }
    }
public:
    void disableDirect() { directFailed=true; }
    Media(QObject *parent, bool take, std::function<bool()> allowed)
        : QObject(parent),active(std::move(allowed)),exclusive(take) {}
    QImage target(QSize size) {
        if (!pair || !storage || !exclusive || !directCapture || directFailed) return {};
        using Ref=std::shared_ptr<void>;
        QImage image(pixels(),size.width(),size.height(),size.width()*4,QImage::Format_ARGB32,
            [](void *p){delete static_cast<Ref *>(p);},new Ref(storage));
        image.setOffset({int(slot),0});
        return image;
    }
    // Scale straight into the sealed single slot. Clip in destination pixels
    // but always use the full-frame transform: independently scaling patches
    // changes the fractional sampling origin and leaves seams at tile edges.
    bool stageScaled(const QImage &image, QSize wire) {
        if (!storage || pair || image.isNull() || image.format()!=QImage::Format_RGB32 ||
            wire.isEmpty() || wire.width()>4096 || wire.height()>2160) return false;
        const auto key=image.cacheKey();
        QRegion repaint;
        if (stagedKey && stagedSize==wire && scaledFrom==image.size()) {
            if (key==stagedKey) return true;
            const QRegion dirty=frameChanges ? frameChanges(stagedKey,key) : QRegion();
            if (!dirty.isEmpty() && image.rect().contains(dirty.boundingRect())) {
                const auto scale=QTransform::fromScale(double(wire.width())/image.width(),
                                                       double(wire.height())/image.height());
                // The Qt CPU bilinear kernel rounds its horizontal fixed-point
                // origin at the start of each span. Keep full scanlines so
                // patches match the original pass exactly, including on SIMD.
                for (const auto &r : dirty) {
                    const QRect rows=scale.mapRect(QRectF(r.adjusted(0,-1,0,1))).toAlignedRect();
                    repaint |= QRect(0,rows.y(),wire.width(),rows.height());
                }
            }
        }
        QImage dst(pixels(),wire.width(),wire.height(),wire.width()*4,QImage::Format_RGB32);
        QPainter painter(&dst);
        if (!painter.isActive()) return false;
        if (!repaint.isEmpty()) painter.setClipRegion(repaint);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(dst.rect(),image);
        stagedKey=key;
        stagedSize=wire;
        scaledFrom=image.size();
        return true;
    }
    char stage(const QImage &image) {
        if (scaledFrom.isValid()) { stagedKey=0; scaledFrom={}; }
        if (!storage || image.isNull() || size_t(image.sizeInBytes())>frameCapacity) return 0;
        // Only the sealed single-slot transport has a read-only peer. A
        // repeated immutable RGB snapshot is already staged there. Still send
        // the normal marker: the peer may need a refresh or AVC refinement.
        const auto key = !pair && image.format()==QImage::Format_RGB32
                         && image.bytesPerLine()==image.width()*4 ? image.cacheKey() : 0;
        if (key && stagedKey && stagedSize==image.size()) {
            if (key==stagedKey) return 'B';
            const auto dirty=frameChanges ? frameChanges(stagedKey,key) : QRegion();
            if (!dirty.isEmpty() && image.rect().contains(dirty.boundingRect())) {
                qsizetype bytes=0;
                for (const auto &rect : dirty) bytes+=qsizetype(rect.width())*rect.height()*4;
                if (bytes<=image.sizeInBytes()/2) {
                    for (const auto &rect : dirty) {
                        const auto width=qsizetype(rect.width())*4;
                        for (int y=rect.top();y<=rect.bottom();++y) {
                            const auto offset=y*image.bytesPerLine()+4*rect.x();
                            memcpy(pixels()+offset,image.constBits()+offset,width);
                        }
                    }
                    stagedKey=key;
                    return 'B';
                }
            }
        }
        stagedKey=0;
        const bool direct=image.constBits()==pixels();
        if (!direct) {
            QImage converted=image.convertToFormat(QImage::Format_RGB32);
            if (converted.isNull() || size_t(converted.sizeInBytes())>frameCapacity) return 0;
            if (converted.bytesPerLine()==converted.width()*4) {
                memcpy(pixels(),converted.constBits(),converted.sizeInBytes());
            } else {
                const qsizetype row=converted.width()*4;
                for (int y=0;y<converted.height();++y)
                    memcpy(pixels()+y*row,converted.constScanLine(y),row);
            }
            stagedKey=key;
            stagedSize=image.size();
        }
        if (!pair) return 'B';
        char mark=char((direct?'D':'P')+slot);
        slot^=1;
        return mark;
    }
    bool start(int transport,bool shared,bool dual,bool fileChannel) {
        int fd[2];
        if (socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,fd)) return false;
        if (!channel.setSocketDescriptor(fd[0])) { close(fd[0]); close(fd[1]); return false; }
        char tag='V';
        int memory=-1;
        if (shared) {
            memory=memfd_create("planux-rdp-frame",MFD_CLOEXEC|MFD_ALLOW_SEALING);
            const size_t length=frameCapacity*(dual?2:1);
            if (memory>=0 && ftruncate(memory,length)==0) {
                auto *data=mmap(nullptr,length,PROT_READ|PROT_WRITE,MAP_SHARED,memory,0);
                if (data!=MAP_FAILED) {
                    int seals=F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL;
                    if (!dual) seals|=F_SEAL_FUTURE_WRITE;
                    if (fcntl(memory,F_ADD_SEALS,seals)==0) {
                        pair=dual; tag=pair?'P':'B';
                        storage={data,[length](void *p){munmap(p,length);}};
                    } else munmap(data,length);
                }
            }
        }
        // Only send a third descriptor to peers that requested the new protocol.
        int transfer[2]={-1,-1};
        if (fileChannel && memory>=0 && tag!='V' &&
            !socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,transfer)) {
            workerFd=transfer[0];
            tag=pair?'S':'T';
        }
        int rights[]={fd[1],memory,transfer[1]};
        size_t bytes=tag=='V' ? sizeof(int) : (workerFd>=0 ? sizeof rights : 2*sizeof(int));
        iovec io{&tag,1};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof rights)]{};
        msghdr msg{};
        msg.msg_iov=&io; msg.msg_iovlen=1; msg.msg_control=control; msg.msg_controllen=CMSG_SPACE(bytes);
        auto *c=CMSG_FIRSTHDR(&msg);
        c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS; c->cmsg_len=CMSG_LEN(bytes);
        memcpy(CMSG_DATA(c),rights,bytes);
        const bool sent=sendmsg(transport,&msg,MSG_NOSIGNAL)==1;
        if (transfer[1]>=0) close(transfer[1]);
        if (memory>=0) close(memory);
        close(fd[1]);
        if (!sent) return false;
        channel.setReadBufferSize(clipLimit+5);
        connect(&channel,&QLocalSocket::readyRead,this,[this]{ process(); });
        connect(&audio,&QProcess::readyReadStandardOutput,this,[this]{
            pendingAudio+=audio.readAllStandardOutput();
            while (pendingAudio.size()>=3840) {
                packet('A',pendingAudio.left(3840));
                pendingAudio.remove(0,3840);
            }
        });
        copySelection=[self=QPointer<Media>(this)](const Formats &formats){
            if (!self || !self->clipEnabled || !self->active()) return;
            self->offerFiles(formats.value("text/uri-list"));
            if (formats.contains("text/uri-list")) return;
            if (formats.contains("image/png") || formats.contains("image/jpeg")) {
                auto [tag,payload]=RemoteFiles::encode(formats);
                if (tag) self->packet(tag,payload);
                return;
            }
            auto bytes=formats.value("text/plain;charset=utf-8",formats.value("text/plain"));
            if (bytes.isNull()) return;
            auto s=QString::fromUtf8(bytes);
            s.replace(QStringLiteral("\r\n"),QStringLiteral("\n"));
            s.replace(QStringLiteral("\n"),QStringLiteral("\r\n"));
            if (s.size()>524287 || s.contains(QChar::Null)) return;
            QByteArray data(s.size()*2,Qt::Uninitialized);
            if (!s.isEmpty()) qToLittleEndian<quint16>(s.constData(),s.size(),data.data());
            self->packet('C',data);
        };
        return true;
    }
    ~Media() override {
        if (workerFd>=0) close(workerFd);
        if (fileWorker.state()!=QProcess::NotRunning) {
            fileWorker.closeWriteChannel();
            if (!fileWorker.waitForFinished(1500)) fileWorker.terminate();
        }
        if (clipOwner && clipEnabled) publish({});
        if (mic.state()!=QProcess::NotRunning) {
            mic.closeWriteChannel();
            mic.waitForFinished(1200);
        }
        channel.abort();
        if (audio.state()!=QProcess::NotRunning) {
            audio.terminate();
            // Let the session helper restore the sink even after disconnection.
            audio.waitForFinished(1500);
        }
    }
};
