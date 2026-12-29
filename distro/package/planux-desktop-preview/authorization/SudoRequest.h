#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

// Decode the actual sudo argv, never a prompt supplied by the caller.
struct SudoRequest {
    QString action;
    QString command;
    static constexpr int limit=4096+64;

    static SudoRequest parse(const QByteArray &bytes) {
        if (bytes.size()>limit || !bytes.endsWith('\0')) return {};
        auto args=bytes.chopped(1).split('\0');
        if (args.size()<7 || args.mid(0,4)!=QList<QByteArray>{"/usr/bin/sudo","-A","-k","-p"}
            || args[5]!="--") return {};
        if (args[4]=="planux" && args.size()==7) {
            const auto match=QRegularExpression(R"(^/usr/libexec/planux-actions/([a-z0-9][a-z0-9-]{0,63})\z)")
                .match(QString::fromLatin1(args[6]));
            return {match.captured(1),{}};
        }
        if (args[4]!="plaagent" || args.size()>6+64) return {};
        return {{},preview(args.mid(6).join('\0')+'\0')};
    }

    static QString preview(const QByteArray &data) {
        if (data.size()>4096 || !data.endsWith('\0')) return {};
        const auto args=data.chopped(1).split('\0');
        if (args.size()>64) return {};
        const auto exe=QString::fromLatin1(args.first());
        if (!QRegularExpression(R"(^/(?:usr/)?s?bin/[a-zA-Z0-9_+.-]+\z)").match(exe).hasMatch()
            || exe.endsWith("/.") || exe.endsWith("/..") || exe.endsWith("/sudo")) return {};
        const QRegularExpression invisible(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])");
        QJsonArray values;
        int size=0;
        for (const auto &raw:args) {
            const auto arg=QString::fromUtf8(raw);
            size+=raw.size()+1;
            if (size>4096 || arg.toUtf8()!=raw || arg.contains(invisible)) return {};
            values.append(arg);
        }
        return QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact));
    }
};
