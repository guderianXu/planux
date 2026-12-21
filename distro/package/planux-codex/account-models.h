#pragma once
#include "chat.h"
#include "inputs.h"
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QSet>
#include <algorithm>

// Keep the old history namespace stable. Only the built-in ChatGPT login
// discovers models. Never send a custom service key to the account endpoint.
class AccountModels {
    QNetworkAccessManager network;
    QElapsedTimer age;
    QByteArray identity;
    Array rows;
    static inline bool implicitModel = false;
    static QByteArray deviceKey(const Chat &defaults) {
        if (!implicitModel || defaults.model != "gpt-5" || !Credentials::deviceTarget(defaults.url)
            || Credentials::external()) return {};
        bool device = false;
        const auto token = Credentials(defaults.url).read(&device);
        return device && Credentials::valid(token) ? token : QByteArray{};
    }
    static QByteArray owner(const QByteArray &token) {
        return QCryptographicHash::hash(token,QCryptographicHash::Sha256);
    }
public:
    static void useAccountDefault() { implicitModel = true; }
    static QString fallback() { return QStringLiteral("gpt-6.3-astra"); }
    static bool legacyFailure(const Object &thread, const Chat &defaults) {
        if (thread["modelProvider"]!="openai" || thread["model"]!="gpt-5"
            || thread["route"]!=defaults.routeId()) return false;
        for (const QJsonValue turn : thread["turns"].toArray())
            if (turn["status"]!="failed" || !turn["error"]["message"].toString().contains("HTTP 400"))
                return false;
        return true;
    }
    static Array parse(const Array &models) {
        QList<Object> visible;
        static const QRegularExpression slug("\\A[a-zA-Z0-9][a-zA-Z0-9_.-]{0,95}\\z");
        QSet<QString> seen;
        for (const QJsonValue m : models) {
            const auto id=m["slug"].toString();
            if (m["visibility"]!="list" || !slug.match(id).hasMatch() || seen.contains(id)
                || id=="gpt-5" || m["supported_in_api"].toBool(true)==false) continue;
            seen.insert(id);
            visible.append(m.toObject());
        }
        std::stable_sort(visible.begin(),visible.end(),[](const Object &a,const Object &b) {
            return a["priority"].toInt(10000)<b["priority"].toInt(10000);
        });
        Array result;
        for (const auto &m : visible) {
            Array efforts;
            const auto id=m["slug"].toString();
            const auto label=m["display_name"].toString(id).left(96);
            for (const QJsonValue e : m["supported_reasoning_levels"].toArray()) {
                const auto level=e["effort"].toString();
                if (QStringList{"none","minimal","low","medium","high","xhigh"}.contains(level))
                    efforts.append(Object{{"reasoningEffort",level},{"description",level}});
            }
            if (efforts.isEmpty()) efforts.append(Object{{"reasoningEffort","medium"},{"description","medium"}});
            Array input{"text"};
            if (Inputs::vision() && m["input_modalities"].toArray().contains("image")) input.append("image");
            result.append(Object{{"id",id},{"model",id},{"displayName",label},{"description",label},
                {"isDefault",result.isEmpty()},{"hidden",false},{"inputModalities",input},
                {"defaultReasoningEffort",m["default_reasoning_level"].toString("medium")},
                {"supportedReasoningEfforts",efforts}});
        }
        return result;
    }
    QString defaultFor(const Chat &defaults) const {
        const auto token=deviceKey(defaults);
        if (token.isEmpty()) return defaults.model;
        return !rows.isEmpty() && owner(token)==identity ? rows.first()["model"].toString() : fallback();
    }
    bool allows(const Chat &defaults,const QString &model) const {
        const auto token=deviceKey(defaults);
        if (token.isEmpty()) return model==defaults.model;
        if (rows.isEmpty() || identity!=owner(token)) return model==fallback();
        for (const QJsonValue row:rows) if (row["model"]==model) return true;
        return false;
    }
    bool load(const Chat &defaults, std::function<void(Array)> done) {
        const auto token=deviceKey(defaults);
        if (token.isEmpty()) return false;
        const auto account=owner(token);
        if (account==identity && !rows.isEmpty() && age.isValid() && age.elapsed()<300000) {
            done(rows);
            return true;
        }
        QNetworkRequest request(QUrl("https://chatgpt.com/backend-api/codex/models?client_version=0.177.3"));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        request.setRawHeader("Authorization","Bearer "+token);
        request.setRawHeader("originator","plaagent");
        request.setRawHeader("Accept","application/json");
        auto *r=network.get(request);
        constexpr int limit=4*1024*1024;
        QTimer::singleShot(12000,r,[r]{ if (!r->isFinished()) r->abort(); });
        QObject::connect(r,&QNetworkReply::readyRead,r,[r]{ if (r->bytesAvailable()>limit) r->abort(); });
        QObject::connect(r,&QNetworkReply::finished,r,[this,r,account,&defaults,done] {
            r->deleteLater();
            if (owner(deviceKey(defaults))!=account) { done({}); return; }
            if (r->error()==QNetworkReply::NoError && r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200
                && r->bytesAvailable()<=limit) {
                const auto values=parse(QJsonDocument::fromJson(r->readAll()).object()["models"].toArray());
                if (!values.isEmpty()) { rows=values; identity=account; age.start(); }
            }
            if (identity==account && !rows.isEmpty()) done(rows);
            else done(parse(Array{Object{{"slug",fallback()},{"visibility","list"}}}));
        });
        return true;
    }
};
