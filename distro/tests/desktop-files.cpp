#include "finder/desktop_workspace.h"
#include "desktop_input_router.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTest>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QMimeData>
#include <QDropEvent>
#include <QDragEnterEvent>
#include <sys/mount.h>
#include <X11/extensions/XTest.h>

#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (false)
#define WAIT(expr) CHECK(QTest::qWaitFor([&] { return bool(expr); }, 8000))

static bool put(const QString &name, const QByteArray &data = "hello") {
    QFile f(name);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

static QVariantMap icon(const DesktopWorkspace &desktop, const QString &name) {
    for (const auto &item : desktop.icons())
        if (item.toMap().value("name").toString() == name) return item.toMap();
    return {};
}

static QPoint center(const DesktopWorkspace &desktop, const QString &name, int width = 800) {
    const auto item = icon(desktop, name);
    return QPoint(width - 68 - 104 * item.value("column").toInt(), 92 + 100 * item.value("row").toInt());
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    // Never run filesystem actions outside the isolated test home.
    const QString home = QDir::current().filePath("home");
    CHECK(home == QDir::homePath());
    const QString dir = home + "/Desktop", a = dir + "/A #%.txt", b = dir + "/B.txt";
    CHECK(!QFileInfo::exists(dir));
    DesktopWorkspace desktop;
    DesktopInputRouter input;
    QQuickView view;
    view.engine()->addImportPath(QDir::current().filePath("linux-desktop/qml"));
    view.rootContext()->setContextProperty("desktopFiles", &desktop);
    view.rootContext()->setContextProperty("inputRouter", &input);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl::fromLocalFile(QDir::current().filePath("linux-desktop/qml/MacosDesktop/Harness.qml")));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    auto *surface = view.rootObject()->findChild<QQuickItem *>("desktopWorkspace");
    auto *menu = view.rootObject()->findChild<QQuickItem *>("desktopContextMenu");
    CHECK(surface && menu);
    WAIT(desktop.files());
    auto *files = qobject_cast<FinderModel *>(desktop.files());
    WAIT(files && !files->loading() && files->canCreateFolder());
    CHECK(files->currentPath() == dir && files->rowCount() == 0);
    if (app.arguments().contains("--test-mounts")) {
        const auto visible = [&] { return icon(desktop, "PlanuxTest").value("volume").toBool(); };
        QTest::qWait(150);
        CHECK(!visible());
        for (int i = 0; i < 2; ++i) {
            CHECK(mount("/dev/planux-test", "/media/PlanuxTest", "tmpfs", 0, nullptr) == 0);
            CHECK(QTest::qWaitFor(visible, 1200));
            CHECK(umount("/media/PlanuxTest") == 0);
            CHECK(QTest::qWaitFor([&] { return !visible(); }, 1200));
        }
    }
    CHECK(put(a) && put(b) && QDir().mkdir(dir + "/Folder"));
    WAIT(!icon(desktop, "A #%.txt").isEmpty() && !icon(desktop, "Folder").isEmpty());
    for (const auto size : {QSize(1280,800), QSize(1024,768), QSize(800,600)}) {
        view.resize(size);
        QTest::qWait(150);
        const QString capture = qEnvironmentVariable("DESKTOP_CAPTURE_DIR");
        if (!capture.isEmpty()) CHECK(view.grabWindow().save(capture + "/" + QString::number(size.width()) + ".png"));
        for (const auto &entry : desktop.icons()) {
            const auto p = center(desktop, entry.toMap().value("name").toString(), size.width());
            CHECK(p.x() >= 48 && p.x() <= size.width()-48 && p.y() >= 78 && p.y() <= size.height()-150);
        }
    }
    QTest::mouseClick(&view, Qt::LeftButton, {}, center(desktop,"A #%.txt"));
    CHECK(files->selectedPaths() == QStringList{a});
    QTest::mouseClick(&view, Qt::LeftButton, Qt::ControlModifier, center(desktop,"B.txt"));
    CHECK(files->selectionCount() == 2);
    QTest::mouseClick(&view, Qt::RightButton, {}, center(desktop,"B.txt"));
    CHECK(menu->isVisible() && files->selectionCount() == 2 && surface->property("lastOpened").toString().isEmpty());
    QTest::keyClick(&view, Qt::Key_Escape);
    QTest::mousePress(&view, Qt::LeftButton, {}, QPoint(590,39));
    QTest::mouseMove(&view, QPoint(799,410), 20);
    QTest::mouseRelease(&view, Qt::LeftButton, {}, QPoint(799,410));
    WAIT(files->selectionCount() == 3);
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(200,350));
    CHECK(files->selectionCount() == 0);
    QTest::mouseDClick(&view, Qt::LeftButton, {}, center(desktop,"Folder"));
    WAIT(surface->property("lastOpened").toString() == dir + "/Folder");
    CHECK(files->currentPath() == dir);
    QTest::mouseClick(&view, Qt::LeftButton, {}, center(desktop,"A #%.txt"));
    CHECK(QUrl(desktop.dragUris(a).trimmed()).toLocalFile() == a);
    QTest::keyClick(&view, Qt::Key_I, Qt::ControlModifier);
    auto *info = surface->findChild<QObject *>("desktopInfo");
    WAIT(info && info->property("opened").toBool() && info->property("summary").toString().contains(a));
    QTest::keyClick(&view, Qt::Key_Escape);
    WAIT(!info->property("visible").toBool() && surface->hasActiveFocus());
    QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
    QMimeData const *offer = app.clipboard()->mimeData();
    CHECK(offer && offer->urls() == QList<QUrl>{QUrl::fromLocalFile(a)});
    QTest::keyClick(&view, Qt::Key_F2);
    QTest::qWait(120);
    for (const char key : QByteArray("renamed.txt")) QTest::keyClick(&view, key);
    QTest::keyClick(&view, Qt::Key_Return);
    const QString renamed = dir + "/renamed.txt";
    WAIT(!icon(desktop,"renamed.txt").isEmpty() && !QFileInfo::exists(a));
    CHECK(!desktop.renameItem(renamed, "B.txt") && QFileInfo::exists(renamed));
    QTest::mouseClick(&view, Qt::RightButton, {}, QPoint(180,200));
    CHECK(menu->isVisible());
    QTest::keyClick(&view, Qt::Key_Return);
    WAIT(!icon(desktop,"未命名文件夹").isEmpty());
    const auto src = home + "/Drop #.txt";
    CHECK(put(src));
    CHECK(!desktop.copyDrop(files, {QUrl("https://example.invalid/file")}, dir));
    CHECK(!desktop.copyDrop(files, {QUrl::fromLocalFile(b)}, dir));
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(src)});
    QDragEnterEvent enter(QPoint(150,200), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QGuiApplication::sendEvent(&view, &enter);
    CHECK(enter.isAccepted());
    QDropEvent drop(QPointF(150,200), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QGuiApplication::sendEvent(&view, &drop);
    CHECK(drop.isAccepted());
    WAIT(!files->operationBusy() && !icon(desktop,"Drop #.txt").isEmpty());
    CHECK(QFileInfo::exists(src));
    CHECK(desktop.copyDrop(files, mime.urls(), dir));
    WAIT(!files->transfers()->conflict().isEmpty());
    files->transfers()->resolveConflict("keep");
    WAIT(!files->operationBusy() && files->rowCount() == 6);
    FinderModel other;
    CHECK(other.setPath(dir + "/Folder"));
    WAIT(!other.loading() && other.canCreateFolder());
    CHECK(desktop.copyDrop(&other, {QUrl::fromLocalFile(b)}, other.currentPath()));
    WAIT(!other.operationBusy() && QFileInfo::exists(dir + "/Folder/B.txt"));
    CHECK(QFileInfo::exists(b));
    const auto paste = home + "/paste.txt";
    CHECK(put(paste) && other.copyToClipboard(paste));
    WAIT(files->hasClipboard());
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(100,350));
    QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
    WAIT(!files->operationBusy() && !icon(desktop,"paste.txt").isEmpty());
    QTest::mouseClick(&view, Qt::LeftButton, {}, center(desktop,"paste.txt"));
    QTest::keyClick(&view, Qt::Key_Delete);
    WAIT(!files->operationBusy() && !QFileInfo::exists(dir + "/paste.txt"));
    CHECK(QFileInfo::exists(paste));
    WAIT(files->canUndoTrash());
    CHECK(files->undoTrash());
    WAIT(!files->operationBusy() && QFileInfo::exists(dir + "/paste.txt") && !files->loading());
    desktop.arrange("kind");
    WAIT(files->sortColumn() == 3 && !files->loading());
    desktop.arrange("name");
    WAIT(files->sortColumn() == 0 && !files->loading());
    QTest::qWait(200);
    // A native grab enters a nested Qt event loop. Schedule the rest of
    // the pointer sequence independently of the source's mouse handler.
    auto *display = XOpenDisplay(nullptr);
    CHECK(display);
    const auto motion = [&](QPoint local) {
        const auto p = view.mapToGlobal(local);
        XTestFakeMotionEvent(display, -1, p.x(), p.y(), 0);
        XFlush(display);
    };
    const auto start = center(desktop, "renamed.txt");
    motion(start);
    XTestFakeButtonEvent(display, 1, True, 0);
    XFlush(display);
    QTimer::singleShot(80, [&] { motion(start - QPoint(25, 0)); });
    QTimer::singleShot(160, [&] { motion(QPoint(315,291)); });
    QTimer::singleShot(260, [&] { motion(QPoint(316,292)); });
    QTimer::singleShot(400, [&] { XTestFakeButtonEvent(display, 1, False, 0); XFlush(display); });
    WAIT(center(desktop,"renamed.txt") == QPoint(316,292));
    XCloseDisplay(display);
    WAIT(QFileInfo::exists(home + "/.config/planux/desktop-layout.json"));
    QTest::qWait(150);
    DesktopWorkspace restored;
    restored.viewport(7,4,0);
    WAIT(restored.order() == "manual" && center(restored,"renamed.txt") == QPoint(316,292));
    restored.viewport(2,2,0);
    WAIT(restored.pages() == 2 && restored.icons().size() == 4);
    restored.viewport(2,2,1);
    WAIT(restored.page() == 1 && restored.icons().size() == 3);
    QTest::mouseClick(&view, Qt::LeftButton, {}, center(desktop,"renamed.txt"));
    QTest::keyClick(&view, Qt::Key_X, Qt::ControlModifier);
    WAIT(other.hasClipboard());
    CHECK(other.pasteAsync(false));
    WAIT(!other.operationBusy() && QFileInfo::exists(dir + "/Folder/renamed.txt")
         && !QFileInfo::exists(renamed) && icon(desktop, "renamed.txt").isEmpty());
    const auto table = home + "/mountinfo";
    CHECK(QDir().mkpath(home + "/sys/dev/block/8:9"));
    CHECK(put(home + "/sys/dev/block/8:9/removable", "1\n"));
    CHECK(put(table,"1 0 8:1 / / rw - ext4 /dev/sda1 rw\n"
                    "2 0 8:9 / /vol/My\\040USB rw - ext4 /dev/sdb1 rw\n"
                    "3 0 8:2 / /data rw - ext4 /dev/sda2 rw\n"
                    "4 0 8:5 / /run/media/SSD rw - ext4 /dev/sdc1 rw\n"));
    CHECK(DesktopWorkspace::mountedVolumes(table, home + "/sys") == QStringList({"/run/media/SSD","/vol/My USB"}));
    CHECK(put(table, "") && DesktopWorkspace::mountedVolumes(table, home + "/sys").isEmpty());
    qInfo() << "Desktop workspace tests passed";
    return 0;
}
