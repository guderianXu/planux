#pragma once
#include <QMenu>
#include <QSystemTrayIcon>
#include <QWindow>
class Controller;

// Qt publishes the context menu via StatusNotifierItem/DBusMenu on Plaos.
class QuickControls final : public QObject {
    Controller &controller;
    QWindow &window;
    QMenu menu;
    QSystemTrayIcon tray;
    QAction *status, *power, *proxy, *tun;
    QMenu *modes, *nodes;
    QVariantList previous;
    quint64 generation = 0;
    void sync();
    void syncNodes();

  public:
    QuickControls(Controller &backend, QWindow &main);
    void showWindow();
    void publish();
    QMenu &contextMenu() { return menu; }
};
