#pragma once
#include <QAbstractListModel>
#include <QQmlPropertyMap>
#include <QPointer>
#include <QRect>
#include <QSet>
#include <functional>
#include <utility>

// Only prepared images enter this FIFO. Deliver at most one scene sync per
// event-loop turn so input and page flips can run between ready displays.
// A head already owns its acquisition token, so it cannot enqueue twice.
class OutputSyncQueue final : public QObject {
    struct Work { QPointer<QObject> owner; std::function<void()> sync; };
    QList<Work> queue;
    bool scheduled = false;
    void post() {
        scheduled = true;
        QMetaObject::invokeMethod(this,[this] {
            while (!queue.isEmpty()) {
                const auto work = queue.takeFirst();
                if (!work.owner) continue;
                QPointer<OutputSyncQueue> guard(this);
                work.sync();
                if (!guard) return;
                break;
            }
            scheduled = false;
            if (!queue.isEmpty()) post();
        },Qt::QueuedConnection);
    }
public:
    void enqueue(QObject *owner, std::function<void()> sync) {
        queue.append(Work{owner,std::move(sync)});
        if (!scheduled) post();
    }
};

// The input scene keeps real window objects. A passive scene exposes only
// presentation values, latched at its own frame rate. All QObject access
// stays on the GUI thread, including insert/remove notifications to Repeaters.
class OutputBindings final : public QAbstractListModel {
public:
    enum Change : unsigned { Geometry = 1, Progress = 2, Space = 4, State = 8 };
    using Intersects = std::function<bool()>;
    explicit OutputBindings(QObject *parent, std::function<void()> wake = {})
        : QAbstractListModel(parent), request(std::move(wake)) {}

    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : int(rows.size());
    }
    QHash<int,QByteArray> roleNames() const override { return {{Qt::UserRole,"modelData"}}; }
    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= rows.size() || role != Qt::UserRole) return {};
        const auto &row = rows.at(index.row());
        return QVariant::fromValue<QObject *>(row.values ? row.values : row.source);
    }
    bool passive() const { return bool(request); }

    // Registry order breaks ties between surfaces with equal stacking order.
    // Never reset a Repeater when a neighbour appears or leaves the viewport.
    QObject *watch(QObject *source, Intersects intersects = {}) {
        auto *owner = new QObject(this);
        auto &entry = entries[source];
        entry.owner = owner;
        entry.intersects = std::move(intersects);
        entry.order = ++sequence;
        connect(source,&QObject::destroyed,owner,[this,source] { forget(source); });
        if (passive()) dirty(source, State);
        else insert(source,entry,nullptr);
        return owner;
    }
    void forget(QObject *source) {
        auto it = entries.find(source);
        if (it == entries.end()) return;
        auto entry = *it;
        entries.erase(it);
        pending.remove(source);
        if (entry.shown) erase(source);
        delete entry.owner;
    }
    void dirty(QObject *source, unsigned flags) {
        auto it = entries.find(source);
        if (it == entries.end() || !passive()) return;
        if (it->flags) {
            it->flags |= flags;
            ++coalesced;
            return;
        }
        if (!it->shown && !it->intersects()) return;
        it->flags = flags;
        const bool first = pending.isEmpty();
        pending.insert(source);
        if (first) request();
    }
    // A batch includes only changes known before this latch. New notifications
    // triggered by constructing a delegate must survive for the following frame.
    void latch() {
        QSet<QObject *> batch;
        batch.swap(pending);
        for (auto *source : std::as_const(batch)) {
            auto it = entries.find(source);
            if (it == entries.end()) continue;
            const auto flags = std::exchange(it->flags,0u);
            if (!it->intersects()) {
                if (it->shown) {
                    it->shown = false;
                    it->values = nullptr;
                    erase(source);
                }
                continue;
            }
            if (!it->shown) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
                auto *values = QQmlPropertyMap::create(it->owner);
#else
                auto *values = new QQmlPropertyMap(it->owner);
#endif
                snapshot(source,values,State);
                if (auto *surface = values->value("surfaceObject").value<QObject *>())
                    connect(surface,&QObject::destroyed,values,[values] {
                        values->insert("surfaceObject",QVariant::fromValue<QObject *>(nullptr));
                    });
                values->freeze();
                insert(source,*it,values);
            } else {
                snapshot(source,it->values,flags);
            }
            ++updates;
        }
    }
    quint64 updates = 0, coalesced = 0;

    static bool visible(const QRect &viewport, QRect geometry, int titleHeight, int shadow,
                        qreal spaceOffset = 0) {
        const auto frame = geometry.adjusted(-shadow,-titleHeight-shadow,shadow,shadow);
        return QRectF(frame).translated(spaceOffset,0).intersects(QRectF(viewport));
    }

private:
    struct Entry {
        QObject *owner = nullptr;
        Intersects intersects;
        QQmlPropertyMap *values = nullptr;
        quint64 order = 0;
        unsigned flags = 0;
        bool shown = false;
    };
    struct Row { QObject *source; QQmlPropertyMap *values; quint64 order; };
    QHash<QObject *,Entry> entries;
    QList<Row> rows;
    QSet<QObject *> pending;
    std::function<void()> request;
    quint64 sequence = 0;

    void insert(QObject *source, Entry &entry, QQmlPropertyMap *values) {
        entry.shown = true;
        entry.values = values;
        const auto order = entry.order;
        int pos = rows.size();
        while (pos && rows[pos-1].order > order) --pos;
        beginInsertRows({},pos,pos);
        rows.insert(pos,Row{source,values,order});
        endInsertRows();
    }
    void erase(QObject *source) {
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).source != source) continue;
            beginRemoveRows({},i,i);
            const auto row = rows.takeAt(i);
            endRemoveRows();
            delete row.values;
            return;
        }
    }
    static void snapshot(QObject *source, QQmlPropertyMap *values, unsigned flags) {
        const auto copy = [&](const char *key) {
            const auto value = source->property(key);
            const auto name = QString::fromLatin1(key);
            if (!values->contains(name) || values->value(name) != value) values->insert(name,value);
        };
        if (flags & (State | Geometry)) copy("displayGeometry");
        if (flags & (State | Progress)) copy("animationProgress");
        if (flags & (State | Space)) {
            copy("spaceTransitionVisible");
            copy("spaceTransitionOffset");
        }
        if (!(flags & State)) return;
        for (const char *key : {"title","active","minimized","maximized","fullscreen","mapped",
                "animationGenie","animationRunning","genieWindowGeometry","genieDockGeometry",
                "genieDockEdge","shellRole","fullscreenControlsAllowed","titleBarHeight",
                "visibleOnCurrentSpace","panelIdle","dockBackdrop","brightnessBackdrop",
                "stackingOrder","animationBufferGeometry","surfaceObject"})
            copy(key);
    }
};
