#include "files.h"
#include "tools.h"
#include <QImageReader>
#include "media.h"
#include "src/finder/file_presentation.h"

namespace {
QMutex registryLock;
QCache<QString,Entry> registry(512);
QCache<QString,QString> captions(512);

QImage frameFromVideo(int fd, int width,int seconds=0,QString *caption=nullptr) {
    const QString input=QString("/proc/%1/fd/%2").arg(getpid()).arg(fd);
    QProcess ffmpeg;
    ffmpeg.setStandardInputFile(QProcess::nullDevice());
    ffmpeg.start("/usr/bin/ffmpeg",{"-nostdin","-hide_banner","-loglevel","info","-threads","2",
        "-protocol_whitelist","file","-format_whitelist","mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mp3,flac,ogg",
        "-i",input,"-ss",QString::number(seconds),"-frames:v","1","-vf",
        QString("scale=%1:min(%2\\,max(1\\,round(%1/dar)))").arg(width).arg(width*6),
        "-pix_fmt","rgb24","-f","rawvideo","pipe:1"});
    if(!ffmpeg.waitForFinished(width<640?2300:3500)){ffmpeg.kill();ffmpeg.waitForFinished();return {};}
    if(caption){
        static const QRegularExpression duration("Duration: ([0-9]+:[0-9]+:[0-9]+)");
        auto time=duration.match(QString::fromUtf8(ffmpeg.readAllStandardError())).captured(1);
        *caption=time.startsWith("00:")?time.mid(3):time;
    }
    const auto rgb=ffmpeg.readAllStandardOutput();
    if(ffmpeg.exitCode()!=0||rgb.size()>8*1024*1024)return {};
    const int stride=width*3;
    if (rgb.isEmpty() || rgb.size()%stride) return {};
    return QImage(reinterpret_cast<const uchar*>(rgb.constData()),width,rgb.size()/stride,
                  stride,QImage::Format_RGB888).copy();
}

QImage readImage(QFile &f,QString ext,QSize bounds,QString *caption=nullptr) {
    if (ext=="jpg") ext="jpeg";
    if (ext=="tif") ext="tiff";
    QImageReader reader(&f,ext.toLatin1());
    reader.setAutoDetectImageFormat(false);
    reader.setAutoTransform(true);
    auto dim=reader.size();
    if (!dim.isValid() || qint64(dim.width())*dim.height()>48000000) return {};
    if(caption)*caption=QString("%1 × %2").arg(dim.width()).arg(dim.height());
    if (dim.width()>bounds.width() || dim.height()>bounds.height())
        reader.setScaledSize(dim.scaled(bounds,Qt::KeepAspectRatio));
    return reader.read();
}
}

QVariantMap Media::describe(const Entry &e) {
    if (e.directory()) return {{"family","folder"},{"badge",""},{"thumb",""}};
    const QFileInfo info(e.path);
    const auto ext=info.suffix().toLower();
    // Never probe protected file contents or follow links for an icon.
    if (!S_ISREG(e.stamp.stx_mode)) return {{"family","link"},{"badge","LINK"},{"thumb",""}};
    const auto mime=QMimeDatabase().mimeTypeForFile(e.path,QMimeDatabase::MatchExtension);
    FinderFile::Presentation kind;
    const auto major=mime.name().section('/',0,0);
    if (!e.locked && !mime.isDefault() && !ext.isEmpty() && !(e.stamp.stx_mode & 0111))
        kind=FinderFile::classify(info,mime);
    else if (QStringList{"image","audio","video","text"}.contains(major)) kind.family=major;
    if (QStringList{"jpg","jpeg","gif","bmp","png","webp","tiff","tif"}.contains(ext)) {
        kind.family="image";
        kind.previewKind="image";
    }
    if (QStringList{"mov","mp4","webm","mkv"}.contains(ext)) kind.family="video";
    if (ext=="pdf") kind.family="pdf";
    if(QStringList{"mp3","flac","m4a","ogg"}.contains(ext))kind.family="audio";
    if (ext=="avi" || ext=="m4v") kind.family="video";
    QString badge=kind.badge.isEmpty()?ext.toUpper().left(5):kind.badge;
    if (badge.isEmpty()) badge="FILE";
    QString url;
    if (!e.locked && (kind.previewKind=="image" || kind.family=="video" || kind.family=="pdf" || kind.family=="audio")) {
        const auto &s=e.stamp;
        QByteArray bytes;
        QDataStream out(&bytes,QIODevice::WriteOnly);
        out<<e.path<<quint64(s.stx_ino)<<quint64(s.stx_mnt_id)<<qint64(s.stx_ctime.tv_sec)
           <<quint32(s.stx_ctime.tv_nsec)<<quint64(s.stx_size);
        const auto token=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
        QMutexLocker guard(&registryLock);
        registry.insert(token,new Entry(e));
        url="image://cleanerthumb/"+token;
    }
    return {{"family",kind.family},{"badge",badge},{"thumb",url}};
}

QImage Media::thumbnail(const QString &token,int seconds) {
    Entry e;
    {
        QMutexLocker guard(&registryLock);
        auto entry=registry.object(token);
        if (!entry) return {};
        e=*entry;
    }
    int fd=Files::safeOpen(e.path,O_RDONLY|O_NONBLOCK);
    if (fd<0) return {};
    QFile f;
    if (!f.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)) {close(fd); return {};}
    if (!Files::same(e,fd,"")) return {};
    const auto ext=QFileInfo(e.path).suffix().toLower();
    const bool video=QStringList{"mov","mp4","m4v","mkv","avi","webm"}.contains(ext);
    QString caption;
    QImage image;
    if(ext=="pdf"){
        auto src=QString("/proc/%1/fd/%2").arg(getpid()).arg(fd);
        image=QImage::fromData(runTool("/usr/bin/pdftoppm",{"-f","1","-l","1","-scale-to","224","-singlefile","-png",src}),"PNG");
    } else if(video || QStringList{"mp3","flac","m4a","ogg"}.contains(ext)){
        image=frameFromVideo(fd,160,seconds,&caption);
    } else image=readImage(f,ext,{160,160},&caption);
    if(!caption.isEmpty()){
        QMutexLocker lock(&registryLock);
        captions.insert(token,new QString(caption));
    }
    if (!Files::same(e,fd,"")) return {};
    return image;
}

QString Media::caption(const QString &url){
    QMutexLocker lock(&registryLock);
    auto text=captions.object(url.section('/',-1));
    return text?*text:QString{};
}
using namespace Files;

QVariantMap Engine::preview(int id,bool system) {
    auto fail=[](QString s){return QVariantMap{{"previewText",s}};};
    if (id<=0 || id>=items.size()) return fail("项目已失效，请重新扫描");
    const auto &e=items[id];
    if (e.directory() || e.locked) return fail("受保护项目不提供预览");
    int fd=safeOpen(e.path,O_RDONLY|O_NONBLOCK);
    if (fd<0) return fail("文件无法打开");
    QFile f;
    if (!f.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)) {close(fd);return fail("文件无法读取");}
    if (!same(e,fd,"")) return fail("文件已变化，请重新扫描");
    const auto ext=QFileInfo(e.path).suffix().toLower();
    if (system) {
        const auto family=Media::describe(e)["family"].toString();
        if (family=="image") return {{"external",family},{"path",e.path},{"id",id}};
        if (!(e.stamp.stx_mode & 0111) && QStringList{"video","audio","pdf","document","sheet","slides","text","markdown"}.contains(family)) {
            // GIO reports missing associations, including in minimal Planux sessions.
            if (!QFileInfo("/usr/bin/gio").isExecutable())
                return {{"external",family},{"path",e.path},{"id",id}};
            QProcess opener;
            opener.setStandardInputFile(QProcess::nullDevice());
            opener.setStandardOutputFile(QProcess::nullDevice());
            opener.setStandardErrorFile(QProcess::nullDevice());
            opener.start("/usr/bin/gio",{"open",e.path});
            if (opener.waitForFinished(3000) && opener.exitStatus()==QProcess::NormalExit && !opener.exitCode())
                return {{"opened",true}};
            if (opener.state()!=QProcess::NotRunning) { opener.kill(); opener.waitForFinished(); }
        }
    }
    auto source=QString("/proc/%1/fd/%2").arg(getpid()).arg(fd);
    QByteArray png;
    QString title;
    if (ext=="pdf") {
        title="PDF · 第 1 页";
        png=runTool("/usr/bin/pdftoppm",{"-f","1","-l","1","-scale-to","1080","-singlefile","-png",source});
        if (png.isEmpty()) return fail("无法生成 PDF 首页。请检查 pdftoppm 是否已安装，或用阅读器打开。");
    } else if (QStringList{"mov","mp4","m4v","mkv","avi","webm"}.contains(ext)) {
        title="视频 · 首帧";
        auto frame=frameFromVideo(fd,640);
        if (frame.isNull()) return fail("视频首帧无法解码，或系统未提供 FFmpeg");
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!frame.save(&buffer,"PNG")) return fail("视频首帧无法解码，或系统未提供 FFmpeg");
    } else if (QStringList{"png","jpg","jpeg","webp","bmp","gif","tif","tiff"}.contains(ext)) {
        title="图片";
        auto image=readImage(f,ext,{1024,768});
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!image.save(&buffer,"PNG")) return fail("无法预览图片");
    } else {
        auto data=f.read(16384);
        return fail(data.contains('\0')?"二进制文件 · "+sizeText(e.stamp.stx_size):QString::fromUtf8(data));
    }
    return {{"previewText",title},{"image","data:image/png;base64,"+QString::fromLatin1(png.toBase64())}};
}
