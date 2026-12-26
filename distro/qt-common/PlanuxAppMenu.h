#pragma once
class QObject;

namespace Planux {
// Call once after loading a QML window. Keep group and item positions stable,
// using visible/enabled for conditional commands. Leave local controls usable
// until systemMenuReady is acknowledged by the desktop.
// Workbenches that replace the full tree can declare systemMenuDynamic: true.
// Each group has a label and items. Nested items hold another items array,
// separators set separator: true, and enabled leaf actions supply run().
// Replace systemMenus atomically when commands or their state changes.
void attachAppMenu(QObject *root);
}
