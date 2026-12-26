#include "PlanuxAppMenu.h"
#ifndef PLANUX_WAYLAND_MENU
void Planux::attachAppMenu(QObject *) {}
#else
#include <QtDBus/QtDBus>
#include <QJSValue>
#include <QWindow>
#include <QTimer>
#include <limits>
#include <private/qdesktopunixservices_p.h>
#include <private/qguiapplication_p.h>
#include <qpa/qplatformintegration.h>

struct PlanuxMenuNode {
    int id = 0;
    QVariantMap properties;
    QVariantList children;
};
Q_DECLARE_METATYPE(PlanuxMenuNode)

QDBusArgument &operator<<(QDBusArgument &out, const PlanuxMenuNode &node)
{
    out.beginStructure();
    out << node.id << node.properties << node.children;
    out.endStructure();
    return out;
}

const QDBusArgument &operator>>(const QDBusArgument &in, PlanuxMenuNode &node)
{
    in.beginStructure();
    in >> node.id >> node.properties >> node.children;
    in.endStructure();
    return in;
}

namespace {
// The Plaos shell owns Finder in both nested and standalone sessions.
// The canonical registrar only exists in a standalone session.
constexpr auto shellService = "org.plaos.Finder";
constexpr auto registrarService = "com.canonical.AppMenu.Registrar";
constexpr auto fileManagerService = "org.freedesktop.FileManager1";
Q_LOGGING_CATEGORY(menuLog, "planux.menu", QtInfoMsg)

class WindowMenu final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "com.canonical.dbusmenu")
public:
    WindowMenu(QWindow *window, QDesktopUnixServices *services)
        : QObject(window), window(window)
    {
        static uint serial = 0;
        path = QStringLiteral("/Planux/Menu%1").arg(++serial);
        qDBusRegisterMetaType<PlanuxMenuNode>();
        if (!bus.registerObject(path, this, QDBusConnection::ExportAllSlots |
                                            QDBusConnection::ExportAllSignals)) return;
        auto *watch = new QDBusServiceWatcher(shellService, bus,
            QDBusServiceWatcher::WatchForOwnerChange, this);
        watch->addWatchedService(registrarService);
        watch->addWatchedService(fileManagerService);
        connect(watch, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this] {
            const auto owner = shellOwner();
            if (owner == shell) return;
            shell = owner;
            cancelPending();
            this->window->setProperty("systemMenuReady", false);
        });
        shell = shellOwner();
        const auto prop = window->metaObject()->property(window->metaObject()->indexOfProperty("systemMenus"));
        if (!prop.hasNotifySignal()) return;
        connect(window, prop.notifySignal(), this, metaObject()->method(metaObject()->indexOfSlot("refresh()")));
        expiry.setSingleShot(true);
        connect(&expiry, &QTimer::timeout, this, [this] { cancelPending(); });
        connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow *focused) {
            if (!pending || !focused) return;
            if (focused != this->window) return cancelPending();
            deliverPending();
        });
        connect(window, &QWindow::activeChanged, this, [this] { deliverPending(); });
        services->registerDBusMenuForWindow(window, bus.baseService(), path);
        connect(window, &QObject::destroyed, this, [services,window] {
            services->unregisterDBusMenuForWindow(window);
        });
        qCDebug(menuLog) << "export" << path << shell;
    }
    ~WindowMenu() override { bus.unregisterObject(path); }

signals:
    void LayoutUpdated(uint revision, int parent);

private slots:
    void refresh() {
        cancelPending();
        actions.clear();
        if (window->property("systemMenuReady").toBool()
            && (dynamic() ? !menus().property("length").toUInt() : !exportable(menus())))
            window->setProperty("systemMenuReady", false);
        emit LayoutUpdated(++revision, 0);
    }

public slots:
    uint GetLayout(int parent, int depth, const QStringList &, PlanuxMenuNode &result)
    {
        if (!fromShell()) return 0;
        const auto groups = menus();
        if (dynamic()) {
            if (builtRevision != revision) {
                builtRevision = revision;
                actions.clear();
                int remaining = 4095;
                tree = {};
                if (!appendItems(tree, groups, 0, true, remaining) || actions.isEmpty()) {
                    tree = {};
                    actions.clear();
                }
            }
            result = parent ? find(tree, parent) : tree;
            if (!parent && depth < 0) window->setProperty("systemMenuReady", !tree.children.isEmpty());
            return revision;
        }
        if (!exportable(groups)) {
            window->setProperty("systemMenuReady", false);
            result = {};
            return revision;
        }
        result = node(groups, 0, 2);
        if (parent != 0) {
            result = find(result, parent);
        } else if (depth < 0 && !result.children.isEmpty()) {
            window->setProperty("systemMenuReady", true);
            qCDebug(menuLog) << "layout" << revision << result.children.size();
        }
        return revision;
    }

    bool AboutToShow(int) { return false; }

    void Event(int id, const QString &event, const QDBusVariant &, uint)
    {
        if (event != "clicked" || !fromShell() || !window->property("systemMenuReady").toBool()
            || !window->isVisible() || window->visibility() == QWindow::Minimized || QGuiApplication::modalWindow()
            || (QGuiApplication::focusWindow() && QGuiApplication::focusWindow() != window)) return;
        if (dynamic() ? !actions.contains(id) : (id <= stride || !(id % stride))) return;
        pending = id;
        expiry.start(1500);
        deliverPending();
    }

private:
    QString shellOwner() const {
        const auto finder = bus.interface()->serviceOwner(shellService).value();
        if (!finder.isEmpty()) return finder;
        // An unbundled Plaos shell uses its own Finder bus name. Only
        // accept the registrar if that same peer also owns FileManager1.
        const auto registrar = bus.interface()->serviceOwner(registrarService).value();
        return !registrar.isEmpty() && registrar == bus.interface()->serviceOwner(fileManagerService).value()
            ? registrar : QString();
    }
    bool dynamic() const { return window->property("systemMenuDynamic").toBool(); }
    void cancelPending() { pending = 0; expiry.stop(); }
    void deliverPending() {
        if (!pending || !window->isActive() || QGuiApplication::focusWindow() != window) return;
        const int id = pending;
        cancelPending();
        if (!window->isVisible() || window->visibility() == QWindow::Minimized || QGuiApplication::modalWindow()
            || !window->property("systemMenuReady").toBool()) return;
        if (dynamic()) {
            auto run = actions.value(id);
            if (!run.isCallable()) return;
            qCDebug(menuLog) << "activate dynamic" << id;
            const auto result = run.call();
            if (result.isError()) qWarning() << "Menu action failed" << result.toString();
            return;
        }
        const auto group = menus().property(id / stride - 1);
        const auto item = group.property("items").property(id % stride - 1);
        auto run = item.property("run");
        if (!available(group) || !available(item) || !run.isCallable()) return;
        qCDebug(menuLog) << "activate" << id;
        const auto result = run.call();
        if (result.isError()) qWarning() << "Menu action failed" << result.toString();
    }

    // Dynamic workbenches replace whole command trees. Never reuse an ID for
    // a different command while a click from the old layout can be in flight.
    bool appendItems(PlanuxMenuNode &parent, const QJSValue &items, int depth, bool enabled, int &remaining) {
        const auto count = items.property("length").toUInt();
        if (!items.isArray() || !count || count > uint(remaining) || depth >= 32) return false;
        remaining -= int(count);
        parent.properties.insert("children-display", "submenu");
        for (uint i = 0; i < count; ++i) {
            const auto item = items.property(i);
            if (nextId == std::numeric_limits<int>::max() || !item.property("label").isString()) return false;
            auto child = node(item, ++nextId, 0);
            const auto children = item.property("items");
            const bool allowed = enabled && available(item);
            if (children.isArray()) {
                if (!appendItems(child, children, depth + 1, allowed, remaining)) return false;
            } else if (!depth) return false;
            else if (item.property("separator").toBool()) child.properties.insert("type", "separator");
            else if (allowed) {
                const auto run = item.property("run");
                if (!run.isCallable()) return false;
                actions.insert(child.id, run);
            }
            parent.children << QVariant::fromValue(child);
        }
        return true;
    }
    // Root is 0. Reserve one block per group, with its header at offset 0.
    static constexpr int stride = 1024;
    bool fromShell() const { return !shell.isEmpty() && message().service() == shell; }
    QJSValue menus() const { return window->property("systemMenus").value<QJSValue>(); }
    static bool flag(const QJSValue &v, const char *name) {
        const auto value = v.property(name);
        return value.isUndefined() || value.toBool();
    }
    static bool available(const QJSValue &v) {
        return v.isObject() && flag(v, "enabled") && flag(v, "visible");
    }
    static bool exportable(const QJSValue &groups) {
        const auto count = groups.property("length").toUInt();
        if (!groups.isArray() || !count || count >= stride) return false;
        uint nodes = 1 + count;
        bool hasVisibleItem = false;
        for (uint index = 0; index < count; ++index) {
            const auto group = groups.property(index);
            const auto items = group.property("items");
            const auto size = items.property("length").toUInt();
            if (!group.property("label").isString() || !items.isArray() || size >= stride) return false;
            nodes += size;
            if (nodes > 4096) return false;
            for (uint position = 0; position < size; ++position) {
                const auto item = items.property(position);
                if (!item.property("label").isString()
                    || (available(group) && available(item) && !item.property("run").isCallable())) return false;
                if (flag(group, "visible") && flag(item, "visible")) hasVisibleItem = true;
            }
        }
        return hasVisibleItem;
    }
    static PlanuxMenuNode node(const QJSValue &value, int id, int level) {
        PlanuxMenuNode n;
        n.id = id;
        if (id) {
            auto label = value.property("label").toString();
            const auto hint = value.property("hint");
            if (hint.isString()) label += "    " + hint.toString();
            n.properties = {{"label", label},
                            {"enabled", flag(value,"enabled")}, {"visible", flag(value,"visible")}};
            const auto checked = value.property("checked");
            if (checked.isBool()) {
                n.properties.insert("toggle-type", "checkmark");
                n.properties.insert("toggle-state", int(checked.toBool()));
            }
        }
        if (level) {
            n.properties.insert("children-display", "submenu");
            const auto items = id ? value.property("items") : value;
            const int count = qMin(items.property("length").toInt(), stride-1);
            for (int i = 1; i <= count; ++i)
                n.children << QVariant::fromValue(node(items.property(i-1), id ? id+i : i*stride, level-1));
        }
        return n;
    }
    static PlanuxMenuNode find(const PlanuxMenuNode &n, int id) {
        if (n.id == id) return n;
        for (const auto &child : n.children) {
            const auto match = find(child.value<PlanuxMenuNode>(), id);
            if (match.id) return match;
        }
        return {};
    }
    QWindow *window;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QString path, shell;
    uint revision = 1;
    uint builtRevision = 0;
    int nextId = 0, pending = 0;
    PlanuxMenuNode tree;
    QHash<int, QJSValue> actions;
    QTimer expiry;
};
}

void Planux::attachAppMenu(QObject *root)
{
    auto *window = qobject_cast<QWindow *>(root);
    if (!window || !QGuiApplication::platformName().startsWith("wayland")
        || !QDBusConnection::sessionBus().isConnected()) return;
    auto *services = dynamic_cast<QDesktopUnixServices *>(
        QGuiApplicationPrivate::platformIntegration()->services());
    if (services && !window->property("_planuxMenuAttached").toBool()) {
        window->setProperty("_planuxMenuAttached", true);
        new WindowMenu(window, services);
    }
}
#include "PlanuxAppMenu.moc"
#endif
