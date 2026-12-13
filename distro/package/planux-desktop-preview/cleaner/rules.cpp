#include "engine.h"
#include "src/finder/trash_store.h"

QString sizeText(qint64 bytes) {
    if (!bytes) return QStringLiteral("0 B");
    return bytes < 0 ? QStringLiteral("未知") : QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}

QString category(const QString &path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (QString(" mp4 mov wav mkv flac mp3 webm png jpg jpeg webp heic gif ").contains(" "+ext+" ")) return "媒体";
    if (QString(" pdf txt md doc docx xls xlsx ppt pptx odt csv ").contains(" "+ext+" ")) return "文档";
    if (path.startsWith("/usr/") || path.startsWith("/opt/") || ext=="appimage") return "应用";
    if (path.startsWith("/var/") || path.startsWith("/etc/") || path.startsWith("/boot/")) return "系统";
    return "其他";
}

Rule classify(const Entry &e, const QString &home, qint64 now) {
    const QString &p = e.path;
    const bool dir = e.directory();
    const QString base = QFileInfo(p).fileName();
    const qint64 age = now - e.stamp.stx_mtime.tv_sec;
    const QString rel = p.startsWith(home+"/") ? p.mid(home.size()+1) : QString();
    if (QFileInfo(p).absolutePath()==TrashStore::homeRoot()+"/files")
        return {"trash","废纸篓","永久删除，无法从废纸篓恢复"};
    if (dir) {
        if (base=="node_modules" || base=="__pycache__" || (base=="target" && QFileInfo::exists(p+"/../Cargo.toml"))
            || QFileInfo::exists(p+"/CMakeCache.txt"))
            return {"dev",base,"构建产物或项目依赖，需重新构建或安装"};
        if (base==".venv" || QFileInfo::exists(p+"/pyvenv.cfg"))
            return {"dev","Python 虚拟环境","可能包含本地依赖，需手动重建"};
        static const QHash<QString,QString> caches{
            {".cache/pip","pip"},{".npm/_cacache","npm"},{".local/share/pnpm/store","pnpm"},
            {".cache/yarn","Yarn"},{".cache/ccache","ccache"},{".cargo/registry","Cargo"},
            {".gradle/caches","Gradle"},{".m2/repository","Maven"}};
        if (caches.contains(rel)) return {"dev",caches[rel],"可能需要重新下载依赖，检查本地产物",1};
        if (rel==".cache/huggingface" || rel==".ollama/models")
            return {"ai","模型仓库","可能包含自训练权重和模型索引"};
        if (rel==".local/share/docker" || rel==".local/share/containers" || p=="/var/lib/docker")
            return {"container","容器数据","仅分析占用，请使用容器管理工具处理"};
        if (rel.startsWith(".config/") && rel.count('/')==1 && !QFileInfo::exists(home+"/.local/share/"+base))
            return {"residue","应用配置待核实","未找到同名数据目录，不能据此认定应用已卸载"};
        return {};
    }
    // Only recognized file shapes in known cache trees, never whole browser profiles.
    static const QRegularExpression thumbs(R"(^\.cache/thumbnails/(normal|large|x-large|xx-large)/[0-9a-f]{32}\.png$)");
    static const QRegularExpression firefox(R"(^\.cache/mozilla/firefox/[^/]+/cache2/entries/[0-9A-Fa-f]{40}$)");
    static const QRegularExpression chrome(R"(^\.cache/(chromium|google-chrome)/(Default|Profile [0-9]+)/Cache/Cache_Data/[0-9a-f]{16}_[0-9]$)");
    if (thumbs.match(rel).hasMatch()) return {"cache","图片缩略图","浏览时重新生成",0};
    if (firefox.match(rel).hasMatch() || chrome.match(rel).hasMatch())
        return {"cache",rel.contains("firefox")?"Firefox 缓存":"Chromium 缓存","请先关闭浏览器，下次访问重新加载",0};
    if ((rel.startsWith(".cache/") || rel.startsWith(".local/state/") || p.startsWith("/var/log/")
         || p.startsWith("/tmp/") || p.startsWith("/var/tmp/") || p.startsWith("/var/crash/")) && age>7*86400) {
        if (base.endsWith(".tmp")) return {"junk","过期临时文件","请核实程序已停止使用",1};
        if (base.endsWith(".crash") || base.endsWith(".dmp")) return {"junk","崩溃报告","将失去诊断记录",1};
        if (age>30*86400 && (base.endsWith(".log") || base.contains(".log.")))
            return {"junk","旧日志","无法再查看对应历史日志",1};
    }
    return {};
}
