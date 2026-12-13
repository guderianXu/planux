#include "display_settings.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <cmath>

namespace {
QByteArray readFile(const QString &path, int limit = 65537)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.read(limit) : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

QRect rect(const QVariant &value)
{
    const auto o = value.toMap();
    return {o["x"].toInt(), o["y"].toInt(), o["width"].toInt(), o["height"].toInt()};
}

void setPosition(QVariant &value, QPoint pos)
{
    auto o = value.toMap();
    o["x"] = pos.x();
    o["y"] = pos.y();
    value = o;
}

bool sameHardware(const QVariantList &a, const QVariantList &b)
{
    if (a.size() != b.size()) return false;
    for (int i = 0; i < a.size(); ++i) {
        const auto left = a[i].toMap(), right = b[i].toMap();
        for (const auto *key : {"name", "displayId", "setupId", "pixelWidth", "pixelHeight"})
            if (left[key] != right[key]) return false;
    }
    return true;
}
}

DisplaySettings::DisplaySettings(bool native)
{
    const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    m_enabled = native && !runtime.isEmpty();
    m_mirror = qgetenv("PLANUX_OUTPUT_MODE") == "mirror";
    m_state = runtime + "/plaos/platform.json";
    m_preview = runtime + "/plaos/displays-preview.json";
    m_file = QDir::homePath() + "/.config/planux/displays.json";
    connect(&m_timer, &QTimer::timeout, this, [this] {
        if (m_seconds <= 1) { reset(); return; }
        --m_seconds;
        refresh();
        emit changed();
    });
}

DisplaySettings::~DisplaySettings() { stopPreview(); }

void DisplaySettings::stopPreview()
{
    if (m_seconds && readFile(m_preview) == m_candidate) QFile::remove(m_preview);
    m_timer.stop();
    m_ready = false;
    m_seconds = 0;
}

void DisplaySettings::report(const QString &message)
{
    m_message = message;
    emit changed();
}

void DisplaySettings::refresh()
{
    if (!m_enabled) return;
    const auto state = QJsonDocument::fromJson(readFile(m_state, 1024 * 1024)).object();
    if (!state["outputs"].isArray()) { m_ready = false; return; }
    QVariantList live;
    bool active = true;
    for (const auto &value : state["outputs"].toArray()) {
        const auto head = value.toObject();
        QVariantMap o;
        for (const auto *key : {"name","x","y","width","height","pixelWidth","pixelHeight",
                                "primary","scale","rotation","displayId","setupId","refreshRates",
                                "requestedHz","refreshHz","vrrCapable","vrr","vrrEnabled"})
            o[key] = head[key].toVariant();
        if (o["name"].toString().isEmpty() || !rect(o).isValid()) { m_ready = false; return; }
        live.append(o);
        active &= head["active"].toBool() && head["presentedFrames"].toInteger() > 0;
    }
    // The KMS group moves the primary to the front. Keep UI indices stable.
    std::sort(live.begin(), live.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap()["name"].toString() < b.toMap()["name"].toString();
    });
    if (!sameHardware(live, m_saved)) {
        const bool edited = dirty();
        stopPreview();
        m_draft = m_saved = live;
        report(edited ? QStringLiteral("显示器连接已变化，已重新加载布局。") : QString());
    } else if (m_seconds) {
        bool rejected = false;
        for (int i = 0; i < live.size(); ++i) {
            auto item = live[i].toMap();
            const auto draft = m_draft[i].toMap();
            if (draft["requestedHz"].toDouble() == 0) item["refreshHz"] = draft["refreshHz"];
            if (item["vrrCapable"].toBool() && item["vrr"] == draft["vrr"] &&
                item["vrrEnabled"].toBool() != draft["vrr"].toBool())
                rejected = true;
            live[i] = item;
        }
        m_ready = !rejected && active && live == m_draft && readFile(m_preview) == m_candidate;
        if (rejected) m_message = QStringLiteral("驱动未接受可变刷新率设置，将自动还原。");
        else if (m_ready) m_message.clear();
    } else if (live != m_saved && !dirty()) {
        m_draft = m_saved = live;
        report({});
    }
}

bool DisplaySettings::editable(int i) const
{
    return m_enabled && !m_mirror && !m_seconds && i >= 0 && i < m_draft.size();
}

void DisplaySettings::update(QVariantList next)
{
    QRect bounds;
    for (const auto &o : std::as_const(next)) bounds |= rect(o);
    if (qMax(bounds.width(), bounds.height()) > 16384)
        return report(QStringLiteral("布局超出桌面尺寸限制。"));
    for (auto &o : next) setPosition(o, rect(o).topLeft() - bounds.topLeft());
    m_draft = next;
    report({});
}

void DisplaySettings::place(int index, QRect target)
{
    // Project the drop onto the nearest clear edge. Include both ends of
    // each neighbour so a third screen can fit beside a staggered stack.
    QRect best;
    double score = 1e30;
    auto consider = [&](QPoint pos) {
        const QRect candidate(pos, target.size());
        for (int k = 0; k < m_draft.size(); ++k)
            if (k != index && candidate.intersects(rect(m_draft[k]))) return;
        const QPointF delta = pos - target.topLeft();
        const double distance = QPointF::dotProduct(delta, delta);
        if (distance < score) { score = distance; best = candidate; }
    };
    if (m_draft.size() == 1) consider({});
    for (int k = 0; k < m_draft.size(); ++k) {
        if (k == index) continue;
        const auto r = rect(m_draft[k]);
        const auto w = target.width(), h = target.height();
        const int x = qBound(r.x()-w+64, target.x(), r.right()+1-64);
        const int y = qBound(r.y()-h+64, target.y(), r.bottom()+1-64);
        for (int edge : {r.x()-w, r.right()+1}) {
            consider({edge, r.y()});
            consider({edge, r.bottom()+1-h});
            if (qMin(qAbs(y-r.y()), qAbs(y-r.bottom()-1+h)) > 64) consider({edge, y});
        }
        for (int edge : {r.y()-h, r.bottom()+1}) {
            consider({r.x(), edge});
            consider({r.right()+1-w, edge});
            if (qMin(qAbs(x-r.x()), qAbs(x-r.right()-1+w)) > 64) consider({x, edge});
        }
    }
    if (!best.isValid()) return report(QStringLiteral("没有可用空间，请先自动排列。"));
    auto next = m_draft;
    auto o = next[index].toMap();
    o["width"] = best.width();
    o["height"] = best.height();
    next[index] = o;
    setPosition(next[index], best.topLeft());
    update(next);
}

void DisplaySettings::moveOutput(int index, int x, int y)
{
    if (!editable(index)) return;
    place(index, QRect(QPoint(x,y), rect(m_draft[index]).size()));
}

void DisplaySettings::transform(int index, double scale, int rotation)
{
    if (!editable(index) || !std::isfinite(scale) || scale < .5 || scale > 4 ||
        rotation < 0 || rotation > 270 || rotation % 90) return;
    auto head = m_draft[index].toMap();
    QSize size(head["pixelWidth"].toInt(), head["pixelHeight"].toInt());
    if (rotation % 180) size.transpose();
    size /= scale;
    if (qMin(size.width(), size.height()) < 320)
        return report(QStringLiteral("缩放后可用空间过小，请降低缩放比例。"));
    head["scale"] = scale;
    head["rotation"] = rotation;
    const auto before = m_draft;
    m_draft[index] = head;
    place(index, QRect(rect(head).topLeft(), size));
    if (!m_message.isEmpty()) { m_draft = before; emit changed(); }
}

void DisplaySettings::primary(int index)
{
    if (!editable(index)) return;
    auto next = m_draft;
    for (int k = 0; k < next.size(); ++k) {
        auto o = next[k].toMap();
        o["primary"] = k == index;
        next[k] = o;
    }
    update(next);
}

void DisplaySettings::cycleRate(int index)
{
    if (!editable(index)) return;
    auto o = m_draft[index].toMap();
    const auto choices = o["refreshRates"].toList();
    if (choices.size() < 2) return;
    const int next = choices.indexOf(o["requestedHz"]) + 1;
    o["requestedHz"] = choices.value(next, 0.);
    o["refreshHz"] = choices.value(next, choices.last());
    m_draft[index] = o;
    report({});
}

void DisplaySettings::toggleVrr(int index)
{
    if (!editable(index)) return;
    auto o = m_draft[index].toMap();
    if (!o["vrrCapable"].toBool()) return;
    o["vrr"] = !o["vrr"].toBool();
    o["vrrEnabled"] = o["vrr"];
    m_draft[index] = o;
    report({});
}

void DisplaySettings::arrange()
{
    if (!editable(0)) return;
    auto next = m_draft;
    int x = 0;
    for (auto &value : next) {
        setPosition(value, {x, 0});
        x += rect(value).width();
    }
    update(next);
}

void DisplaySettings::apply()
{
    refresh();
    if (!editable(0) || !dirty()) return;
    m_original = readFile(m_file);
    auto root = QJsonDocument::fromJson(m_original).object();
    if (QFile::exists(m_file) && (!root["outputs"].isObject() || m_original.size() > 65536))
        return report(QStringLiteral("无法读取现有显示配置，未覆盖文件。"));
    auto profiles = root["outputs"].toObject();
    for (const auto &name : profiles.keys()) {
        auto profile = profiles.value(name).toObject();
        if (profile.value("primary").toBool()) {
            profile.remove("primary");
            profiles[name] = profile;
        }
    }
    auto setups = root["setups"].toObject();
    const auto key = m_draft.first().toMap()["setupId"].toString();
    QJsonObject ids, remembered;
    for (const auto &value : std::as_const(m_draft)) {
        const auto o = value.toMap();
        const auto name = o["name"].toString();
        auto profile = profiles.value(name).toObject();
        for (const auto *key : {"x","y","scale","rotation","primary"})
            profile[key] = QJsonValue::fromVariant(o[key]);
        if (o["requestedHz"].isValid()) profile["refreshHz"] = o["requestedHz"].toDouble();
        if (o["vrr"].isValid()) profile["vrr"] = o["vrr"].toBool();
        const auto id = o["displayId"].toString();
        ids[name] = id;
        remembered[id] = profile;
        profiles[name] = profile;
    }
    if (!key.isEmpty()) {
        setups[key] = remembered;
        root["setups"] = setups;
        root["activeSetup"] = key;
        root["outputIds"] = ids;
    }
    root["outputs"] = profiles;
    m_candidate = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (m_candidate.size() > 65536 || !writeFile(m_preview, m_candidate))
        return report(QStringLiteral("无法写入临时布局。"));
    m_seconds = 15;
    m_timer.start(1000);
    report({});
}

void DisplaySettings::keep()
{
    if (!m_seconds) return;
    refresh();
    if (!m_ready) return;
    if (readFile(m_file) != m_original) {
        reset();
        return report(QStringLiteral("配置已在其他位置更改，已取消预览。"));
    }
    if (!QDir().mkpath(QDir::homePath() + "/.config/planux") || !writeFile(m_file, m_candidate))
        return report(QStringLiteral("无法保存布局，将自动还原。"));
    stopPreview();
    m_saved = m_draft;
    report({});
}

void DisplaySettings::reset()
{
    stopPreview();
    m_draft = m_saved;
    report({});
}
