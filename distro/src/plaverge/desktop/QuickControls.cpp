#include "QuickControls.h"
#include "../Controller.h"
#include <QApplication>

QuickControls::QuickControls(Controller &backend, QWindow &main)
    : controller(backend), window(main), tray(QApplication::windowIcon()) {
    menu.addAction("打开 PlaVerge", this, &QuickControls::showWindow);
    status = menu.addAction(QString());
    status->setEnabled(false);
    power = menu.addAction(QString(), this, [this] {
        if (controller.working())
            return;
        if (!controller.running() && !controller.recovering() && !controller.configured() &&
            controller.subscription().isEmpty()) {
            window.setProperty("page", 2);
            showWindow();
        } else
            controller.toggle();
    });
    menu.addSeparator();
    proxy = menu.addAction("系统代理", this, [this] {
        controller.setSystemProxy(!controller.hasProxy());
        sync();
    });
    proxy->setCheckable(true);
    tun = menu.addAction("TUN 模式", this, [this] {
        controller.toggleTun(!controller.hasTun());
        sync();
    });
    tun->setCheckable(true);
    modes = menu.addMenu("代理模式");
    const QStringList keys = {"rule", "global", "direct"};
    const QStringList labels = {"规则", "全局", "直连"};
    for (int i = 0; i < keys.size(); ++i) {
        auto *action = modes->addAction(labels[i], this, [this, key = keys[i]] {
            if (controller.ready() && controller.currentMode() != key)
                controller.setMode(key);
            sync();
        });
        action->setData(keys[i]);
        action->setCheckable(true);
    }
    nodes = menu.addMenu("切换节点");
    menu.addSeparator();
    menu.addAction("停止并退出", &controller, &Controller::quitApplication);
    connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick)
            showWindow();
        else if (reason == QSystemTrayIcon::Trigger) {
            if (window.property("trayAction").toInt() == 1 && window.isVisible() &&
                window.visibility() != QWindow::Minimized && controller.property("backgroundAvailable").toBool())
                window.hide();
            else
                showWindow();
        }
    });
    connect(&controller, &Controller::changed, this, &QuickControls::sync, Qt::QueuedConnection);
    connect(&menu, &QMenu::aboutToShow, this, &QuickControls::sync);
    sync();
}

void QuickControls::publish() {
    tray.setContextMenu(&menu);
    tray.show();
}

void QuickControls::showWindow() {
    if (window.visibility() == QWindow::Minimized)
        window.showNormal();
    else
        window.show();
    window.raise();
    window.requestActivate();
}

void QuickControls::sync() {
    const auto message = controller.currentStatus();
    if (status->text() != message) {
        status->setText(message);
        tray.setToolTip("PlaVerge · " + message);
    }
    power->setText(controller.recovering()                                           ? "取消恢复"
                   : controller.running()                                            ? "停止核心"
                   : controller.configured() || !controller.subscription().isEmpty() ? "启动核心"
                                                                                     : "添加订阅");
    power->setEnabled(!controller.working());
    proxy->setChecked(controller.hasProxy());
    proxy->setEnabled(!controller.working() && (controller.hasProxy() || controller.ready()));
    tun->setChecked(controller.hasTun());
    tun->setEnabled(controller.supportsTun() && !controller.working() && !controller.recovering() &&
                    (!controller.running() || controller.ready()));
    modes->setEnabled(controller.ready());
    for (auto *action : modes->actions())
        action->setChecked(action->data() == controller.currentMode());
    syncNodes();
    nodes->setEnabled(controller.ready() && !nodes->isEmpty());
}

void QuickControls::syncNodes() {
    if (generation == controller.session() && previous == controller.selectorGroups())
        return;
    generation = controller.session();
    previous = controller.selectorGroups();
    const auto oldMenus=nodes->findChildren<QMenu *>(QString(),Qt::FindDirectChildrenOnly);
    nodes->clear();
    for (auto *old:oldMenus) old->deleteLater();
    int count = 0;
    // Keep the exported menu small even for profiles with thousands of nodes.
    for (const auto &v : previous) {
        const auto group = v.toMap();
        if (group["type"] != "Selector" || group["all"].toList().isEmpty())
            continue;
        if (count==100) { ++count; break; }
        const QString name = group["name"].toString();
        auto *sub = nodes->addMenu(QString(name).replace("&", "&&"));
        for (const auto &value : group["all"].toList()) {
            if (++count > 100)
                break;
            const auto node = value.toString();
            auto *action = sub->addAction(QString(node).replace("&", "&&"));
            action->setCheckable(true);
            action->setChecked(group["now"].toString() == node);
            connect(action, &QAction::triggered, this,
                    [this, action, name, node, epoch = generation](bool checked) {
                        action->setChecked(!checked);
                        if (checked && controller.ready() && controller.session() == epoch)
                            controller.choose(name, node);
                    });
        }
        if (count > 100)
            break;
    }
    if (count > 100)
        nodes->addAction("查看全部节点…", this, [this] {
            window.setProperty("page", 1);
            showWindow();
        });
}
