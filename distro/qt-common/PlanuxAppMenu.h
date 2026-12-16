#pragma once
class QObject;

namespace Planux {
// Call once after loading a QML window. Keep group and item positions stable,
// using visible/enabled for conditional commands. Leave local controls usable
// until systemMenuReady is acknowledged by the desktop.
void attachAppMenu(QObject *root);
}
