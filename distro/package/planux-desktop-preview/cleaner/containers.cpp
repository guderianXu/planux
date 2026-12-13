#include "engine.h"
#include "tools.h"

namespace {
QByteArray docker(QStringList args,int timeout=4500) {
    // Restrict management to the local engine. No remote context or privilege escalation.
    return runTool("/usr/bin/docker",QStringList{"--host","unix:///var/run/docker.sock"}+args,timeout);
}
}
QVariantMap Engine::containers(QString command, QString id) {
    QVariantList rows;
    QString note;
    if (!QFileInfo::exists("/usr/bin/docker")) note="系统未安装 Docker CLI，以下仅显示磁盘目录";
    else {
        if (!command.isEmpty()) {
            QByteArray reply;
            // No force on container or image removal. A newly active container is refused by Docker.
            if (command=="builder" && id=="7d")
                reply=docker({"builder","prune","--filter","until=168h","--force"},60000);
            else if (candidates.contains(command+id)) {
                if (command=="container") reply=docker({"container","rm",id},30000);
                if (command=="image" && docker({"images","-q","--no-trunc","--filter","dangling=true"}).split('\n').contains(id.toUtf8()))
                    reply=docker({"image","rm","--no-prune",id},30000);
            }
            note=reply.isEmpty()?"操作未确认，请检查资源状态和权限":"Docker 回执 · "+QString::fromUtf8(reply.left(220)).simplified();
        }
        candidates.clear();
        auto df=docker({"system","df","--format","{{.Type}} · {{.Size}} · 可回收 {{.Reclaimable}}"});
        if (df.isEmpty()) note+=" 本地 Docker 服务不可用或没有访问权限";
        else {
            note+="\n"+QString::fromUtf8(df).trimmed();
            auto append=[&](QString kind,QStringList args) {
                static const QRegularExpression valid("^(sha256:)?[a-f0-9]{64}$");
                for (auto line:docker(args).split('\n')) {
                    auto token=QString::fromLatin1(line.split(' ').first());
                    if (!valid.match(token).hasMatch() || candidates.contains(kind+token)) continue;
                    candidates.insert(kind+token);
                    rows<<QVariantMap{{"kind",kind},{"id",token},{"label",QString::fromUtf8(line)}};
                }
            };
            append("container",{"ps","-a","--no-trunc","--filter","status=exited","--format","{{.ID}} {{.Names}} · {{.Status}}"});
            append("image",{"images","--no-trunc","--filter","dangling=true","--format","{{.ID}} {{.Size}} · {{.CreatedSince}}"});
            rows<<QVariantMap{{"kind","builder"},{"id","7d"},{"label","未使用超过 7 天的悬空构建缓存"}};
        }
    }
    return {{"docker",rows},{"dockerNote",note.trimmed()}};
}
