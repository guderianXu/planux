#include "tools.h"
#include "files.h"
#include "media.h"
#include <QImage>
#include <cmath>
using namespace Files;
QByteArray fingerprint(const Entry &e,Control &c,bool sample) {
    int fd=safeOpen(e.path,O_RDONLY|O_NONBLOCK);
    if(fd<0)return {};
    QFile file;
    if(!file.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)){close(fd);return {};}
    if(!same(e,fd,""))return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(sample){
        qint64 size=e.stamp.stx_size;
        for(qint64 pos:QList<qint64>{0,size/2-2048,size-4096}){
            if(!file.seek(pos))return {};
            auto b=file.read(4096);
            if(b.size()!=4096)return {};
            hash.addData(b);
        }
    }else{
        char block[131072];
        while(c.proceed()){
            auto n=file.read(block,sizeof block);
            if(n<0)return {};
            if(!n)break;
            hash.addData(QByteArrayView(block,n));
        }
    }
    return !c.stop && same(e,fd,"")?hash.result():QByteArray{};
}

void Engine::findDuplicates(Control &c) {
    QHash<quint64,QVector<int>> sizes;
    witnesses.clear(); digests.clear();
    for(int i=1;i<items.size();++i){
        auto &e=items[i];e.group.clear();
        if(!e.directory() && !e.locked && e.stamp.stx_size && e.rule.page!="trash")
            sizes[e.stamp.stx_size].append(i);
    }
    int group=0;
    for(const auto &bucket:std::as_const(sizes)){
        if(bucket.size()<2)continue;
        QHash<QByteArray,QVector<int>> sampled;
        for(int i:bucket){
            if(!c.proceed())return;
            auto &e=items[i];
            auto sig=e.stamp.stx_size>16384?fingerprint(e,c,true):QByteArray("small");
            if(!sig.isEmpty())sampled[sig].append(i);
        }
        for(const auto &set:std::as_const(sampled)){
            if(set.size()<2)continue;
            QHash<QByteArray,QVector<int>> hashes;
            for(int i:set){
                if(!c.proceed())return;
                ++c.count;
                auto &e=items[i];
                auto &s=e.stamp;
                auto key=QString("%1/%2/%3/%4/%5").arg(s.stx_mnt_id).arg(s.stx_ino).arg(s.stx_size).arg(s.stx_ctime.tv_sec).arg(s.stx_ctime.tv_nsec);
                auto digest=index.digest(key);
                if(digest.size()!=32){
                    digest=fingerprint(e,c,false);
                    if(!digest.isEmpty())index.digest(key,digest);
                }
                if(!digest.isEmpty())hashes[digest].append(i);
            }
            for(auto it=hashes.cbegin();it!=hashes.cend();++it)if(it.value().size()>1){
                auto label=QString("重复组 %1").arg(++group);
                digests[label]=it.key();
                for(int id:it.value())items[id].group=label;
            }
        }
    }
    duplicates=!c.stop;
}

QVariantList Engine::suggest(const QVariantMap &args,Control &c){
    if(!duplicates)return {};
    selectRows(args,c);
    QHash<QString,int> keep;
    const auto rule=args["keep"].toInt();
    const auto preferred=args["preferred"].toString();
    auto rank=[&](int i)->qint64{
        auto &e=items[i];
        if(rule==1)return e.stamp.stx_mtime.tv_sec;
        if(rule==2)return !preferred.isEmpty() && within(e.path,preferred);
        if(rule==3)return !within(e.path,QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
        if(rule==4)return !e.path.contains(QRegularExpression(R"((副本|copy|\(\d+\))(?=\.|$))",QRegularExpression::CaseInsensitiveOption));
        return -(e.stamp.stx_mask&STATX_BTIME?e.stamp.stx_btime.tv_sec:e.stamp.stx_mtime.tv_sec);
    };
    for(int i:std::as_const(sorted)){
        auto &id=keep[items[i].group];
        if(!id || rank(i)>rank(id))id=i;
    }
    QVariantList out;
    for(int i:std::as_const(sorted))if(keep[items[i].group]!=i && allowed(items[i],"move"))out<<i;
    return out;
}

// dHash candidates are confirmed with luminance similarity. Never auto-select.
struct Signature{quint64 bits=0;QImage gray;};
static Signature signature(QImage image){
    Signature s;
    if(image.isNull())return s;
    s.gray=image.scaled(32,32,Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    auto small=s.gray.scaled(9,8,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    for(int y=0;y<8;++y)for(int x=0;x<8;++x)
        s.bits=(s.bits<<1)|(small.constScanLine(y)[x]>small.constScanLine(y)[x+1]);
    return s;
}
static double similarity(const Signature&a,const Signature&b){
    if(qPopulationCount(a.bits^b.bits)>12)return 0;
    double x=0,y=0,xx=0,yy=0,xy=0;
    for(int i=0;i<1024;++i){
        double u=a.gray.constBits()[i],v=b.gray.constBits()[i];
        x+=u;y+=v;xx+=u*u;yy+=v*v;xy+=u*v;
    }
    x/=1024;y/=1024;
    return (2*x*y+6.5025)*(2*(xy/1024-x*y)+58.5225)/
        ((x*x+y*y+6.5025)*(xx/1024+yy/1024-x*x-y*y+58.5225));
}
// Compare the energy envelope of decoded mono audio. A matching signature
// is only a review hint and never goes through the exact duplicate selector.
static QByteArray audioSignature(const Entry &e){
    int fd=Files::safeOpen(e.path,O_RDONLY|O_NONBLOCK);
    if(fd<0)return {};
    QFile input;
    if(!input.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)){close(fd);return {};}
    if(!Files::same(e,fd,""))return {};
    auto header=input.peek(44);
    QByteArray pcm;
    int hz=8000;
    auto field=[&](int offset){return qFromLittleEndian<quint16>(header.constData()+offset);};
    if(header.size()==44 && header.startsWith("RIFF") && header.mid(8,8)=="WAVEfmt " &&
       header.mid(36,4)=="data" && field(20)==1 && field(22)==1 && field(34)==16){
        hz=qFromLittleEndian<quint32>(header.constData()+24);
        if(hz<4000||hz>96000)return {};
        input.seek(44);pcm=input.read(hz*2*30);
    }else{
        pcm=runTool("/usr/bin/ffmpeg",{"-nostdin","-loglevel","error","-threads","1",
            "-protocol_whitelist","file","-format_whitelist","mp3,wav,flac,ogg,mov,mp4,m4a,3gp,3g2,mj2",
            "-i",QString("/proc/%1/fd/%2").arg(getpid()).arg(fd),"-vn","-ac","1","-ar","8000",
            "-t","30","-f","s16le","pipe:1"});
    }
    if(!Files::same(e,fd,"")||pcm.size()<hz*4)return {};
    QByteArray bits;
    qint64 previous=-1;
    int frames=hz/10;
    for(int start=0;start+frames<=pcm.size()/2;start+=frames){
        qint64 sum=0;
        for(int n=start;n<start+frames;++n)sum+=qAbs(int(qFromLittleEndian<qint16>(pcm.constData()+n*2)));
        if(previous>=0)bits.append(sum>previous?'1':'0');
        previous=sum;
    }
    if(bits.count('1')<5||bits.count('0')<5)return {};
    return QCryptographicHash::hash(bits,QCryptographicHash::Sha256);
}

void Engine::matchMedia(Control&c){
    similar.clear();
    QHash<QByteArray,int> audio;
    int unreadable=0;
    QHash<int,QList<Signature>> reps;
    QMultiHash<quint32,int> bands;
    int group=0;
    for(int i=1;i<items.size() && c.proceed();++i){
        const auto &e=items[i];
        if(e.locked||e.directory()||e.rule.page=="trash")continue;
        auto ext=QFileInfo(e.path).suffix().toLower();
        if(QStringList{"mp3","flac","m4a","ogg","wav"}.contains(ext)){
            ++c.count;
            auto sig=audioSignature(e);
            if(sig.isEmpty()){++unreadable;continue;}
            if(!audio.contains(sig)){audio[sig]=i;continue;}
            int id=audio[sig];
            if(!similar.contains(id))similar[id]=QString("音频候选 %1").arg(++group);
            similar[i]=similar[id];continue;
        }
        bool video=QStringList{"mp4","mov","m4v","avi","mkv","webm"}.contains(ext);
        if(!video && !QStringList{"jpg","jpeg","png","webp","bmp","gif","tif","tiff"}.contains(ext))continue;
        ++c.count;
        auto token=Media::describe(e)["thumb"].toString().section('/',-1);
        QList<Signature> frames;
        for(int sec:QList<int>{0,2,6}){
            if(!c.proceed())return;
            auto frame=signature(Media::thumbnail(token,sec));
            if(frame.gray.isNull())break;
            frames<<frame;
            if(!video)break;
        }
        if(frames.isEmpty() || (video && frames.size()<2)){++unreadable;continue;}
        auto key=[&](int k){return quint32((frames.first().bits>>(k*8))&255)+256*k+4096*frames.size();};
        QSet<int> candidates;
        for(int k=0;k<8 && candidates.size()<512;++k){
            auto range=bands.equal_range(key(k));
            for(auto it=range.first;it!=range.second && candidates.size()<512;++it)candidates.insert(it.value());
        }
        bool found=false;
        for(int id:candidates){
            const auto &other=reps[id];
            double score=0;
            for(int k=0;k<frames.size();++k)score+=similarity(other[k],frames[k])/frames.size();
            if(score<0.92)continue;
            if(!similar.contains(id))similar[id]=QString("相似组 %1").arg(++group);
            similar[i]=similar[id];found=true;break;
        }
        if(!found){
            if(reps.size()>=50000){message="媒体候选达到内存上限，请缩小范围";break;}
            reps.insert(i,frames);
            for(int k=0;k<8;++k)bands.insert(key(k),i);
        }
    }
    if(c.stop)similar.clear();
    else if(unreadable)message+=QString(" · %1 项采样不足或格式不支持").arg(unreadable);
}
