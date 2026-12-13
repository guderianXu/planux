#include "planux_apps.h"
#include "desktop_input_router.h"
#include "finder/finder_model.h"
#include "finder/text_document.h"
#include "finder/text_editor_metrics.h"
#include "finder/text_editor_preferences.h"
#include "terminal/terminal_surface.h"
#include "screenshot_selection_overlay.h"
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QtTest>
#include <QDirIterator>

class AppsTest : public QObject {
    Q_OBJECT
    const QString home = QDir::homePath();
    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static bool write(const QString &path, const QByteArray &data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }
private slots:
    void documents() {
        const QString dest = home + "/note.txt";
        TextDocument doc;
        doc.open("");
        QVERIFY(doc.writable());
        doc.setText("第 1 行\nhello");
        doc.saveAs(dest);
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(doc.path(), dest);
        QCOMPARE(read(dest), doc.text().toUtf8());
        QVERIFY(!doc.modified());
        QVERIFY(write(dest, "other"));
        doc.setText("unsaved");
        doc.save();
        QTRY_VERIFY(!doc.busy());
        QVERIFY(doc.modified() && !doc.error().isEmpty());
        QCOMPARE(read(dest), "other");
        doc.saveAs(home + "/copy.txt");
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(read(home + "/copy.txt"), "unsaved");
        doc.saveAs(dest);
        QTRY_VERIFY(!doc.busy());
        QCOMPARE(read(dest), "other");
        QVERIFY(!doc.error().isEmpty());
    }
    void files() {
        const auto stop = std::make_shared<std::atomic_bool>(false);
        const auto root = home + "/资料";
        QVERIFY(QDir().mkpath(root + "/sub"));
        QVERIFY(write(root + "/sub/Hello.txt", "hello"));
        QVERIFY(write(root + "/.hidden", "data"));
        const auto search = FileJob::run("search", {root}, "HELLO", false, stop);
        QCOMPARE(search["paths"].toStringList(), QStringList{root + "/sub/Hello.txt"});
        const auto zip = FileJob::run("zip", {root}, "资料.zip", false, stop);
        QVERIFY2(zip.contains("path"), qPrintable(zip["error"].toString()));
        const auto unpack = FileJob::run("extract", {zip["path"].toString()}, "", false, stop);
        QVERIFY2(unpack.contains("path"), qPrintable(unpack["error"].toString()));
        QCOMPARE(unpack["path"].toString(), home + "/资料 (2)");
        QCOMPARE(read(unpack["path"].toString() + "/资料/sub/Hello.txt"), "hello");
        QCOMPARE(read(unpack["path"].toString() + "/资料/.hidden"), "data");
        QVERIFY(FileJob::run("extract", {home + "/escape.zip"}, "", false, stop).contains("error"));
        QVERIFY(!QFileInfo::exists(home + "/escape"));
        QCOMPARE(QDir(home).entryList({".planux-*"}, QDir::Hidden | QDir::Dirs).size(), 0);
        *stop = true;
        QVERIFY(FileJob::run("zip", {root}, "cancelled.zip", false, stop).contains("error"));
        QVERIFY(!QFileInfo::exists(home + "/cancelled.zip"));
    }
    void terminal() {
        TerminalSurface pane;
        pane.setSize({800, 400});
        QVERIFY(pane.start(home));
        pane.sendText("printf 'Planux%s\\n' 'SearchResult'\r");
        QTRY_VERIFY_WITH_TIMEOUT(pane.findText("planuxsearchresult", false), 5000);
        QCOMPARE(pane.selectedText(), "PlanuxSearchResult");
        QVERIFY(pane.findText("PLANUXSEARCHRESULT", true));
        QVERIFY(!pane.pastePaths({QUrl::fromLocalFile("/tmp/a\nb")}));
        QVERIFY(pane.pastePaths({QUrl::fromLocalFile("/tmp/a'b")}));
        pane.closeSession();
    }
    void capture() {
        QQuickWindow window;
        window.resize(800, 500);
        ScreenshotSelectionOverlay overlay(&window);
        const auto folder = home + "/pictures";
        overlay.setPicturesRoot(folder);
        QImage copied;
        overlay.setClipboardPublisher([&](const QByteArray &png) { return copied.loadFromData(png); });
        overlay.setCaptureRequest([](auto deliver) {
            QImage frame(800, 500, QImage::Format_RGB32);
            frame.fill(Qt::white);
            deliver(frame);
            return true;
        });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(overlay.start());
        auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(&window, Qt::LeftButton, {}, from);
            QTest::mouseMove(&window, to);
            QTest::mouseRelease(&window, Qt::LeftButton, {}, to);
        };
        drag({100, 60}, {700, 360});
        // Mask and arrow buttons in the selection toolbar.
        QTest::mouseClick(&window, Qt::LeftButton, {}, {378, 396});
        drag({180, 120}, {280, 200});
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::mouseClick(&window, Qt::LeftButton, {}, {337, 396});
        drag({310, 200}, {450, 200});
        QTest::keyClick(&window, Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(!overlay.isActive());
        QCOMPARE(copied.size(), QSize(600,300));
        QCOMPARE(copied.pixelColor(110,90), QColor(Qt::black));
        QVERIFY(copied.pixelColor(250,140) != QColor(Qt::white));
        QVERIFY(!QFileInfo::exists(folder));
        QVERIFY(overlay.start());
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(!overlay.isActive());
        QCOMPARE(copied.size(), QSize(800,500));
        QDirIterator png(folder, {"*.png"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(png.hasNext());
    }
    void shortcutGuide() {
        QQmlEngine engine;
        engine.addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        engine.rootContext()->setContextProperty("assetProvider", QVariantMap{});
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import MacosDesktop 1.0
Window {
    id: host
    width: 740; height: 620; visible: true
    property int matchCount: guide.matches.length
    property bool guideOpen: guide.fixtureVisible
    property string scopes: guide.matches.map(row => row.scope).join(",")
    property bool discoverable: sidebar.filteredEntries().includes("键盘快捷键")
    SettingsSidebar {
        id: sidebar
        width: 232; height: parent.height; searchText: "快捷键"
        onShortcutGuideRequested: guide.present()
    }
    SettingsCatalogPane {
        id: keyboard
        anchors.left: sidebar.right; anchors.right: parent.right
        height: parent.height
        pageTitle: "键盘"; pageKind: "键盘"
        onShortcutGuideRequested: guide.present()
    }
    ShortcutGuide { id: guide; parentWindow: host }
    BuiltinMenuCommands { id: commands }
    function checkScopes() {
        guide.category = guide.categories.indexOf("终端")
        if (guide.matches.length !== 1 || guide.matches[0].scope !== "终端") return false
        guide.query = "不存在的快捷键"
        if (guide.matches.length !== 0) return false
        commands.run("clearFilter", guide, null)
        return guide.category === 0 && !guide.query && guide.matches.length > 60
    }
})", QUrl::fromLocalFile(QDir::currentPath() + "/ShortcutGuideTest.qml"));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> root(component.create());
        auto *host = qobject_cast<QQuickWindow *>(root.data());
        QVERIFY(host && QTest::qWaitForWindowExposed(host));
        auto *guide = root->findChild<QQuickWindow *>("shortcutGuideWindow");
        QVERIFY(guide);
        QVERIFY(root->property("discoverable").toBool());
        QVERIFY(!root->property("guideOpen").toBool());
        // Activate the real first keyboard settings row, including its pointer handler.
        QTest::mouseClick(host, Qt::LeftButton, {}, QPoint(330, 42));
        QTRY_VERIFY(root->property("guideOpen").toBool());
        QVERIFY(QTest::qWaitForWindowExposed(guide));
        guide->setProperty("query", "ctrl + shift + f");
        QCOMPARE(root->property("scopes").toString(), "访达,终端");
        QVariant checked;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "checkScopes", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        guide->setProperty("query", "旋转");
        QCOMPARE(root->property("scopes").toString(), "图片查看器");
        guide->setProperty("query", "Ctrl+Shift+S");
        QCOMPARE(root->property("scopes").toString(), "截图");
        QTest::keyClick(guide, Qt::Key_Escape);
        QTRY_VERIFY(root->property("matchCount").toInt() > 60);
        QTest::keyClick(guide, Qt::Key_Escape);
        QTRY_VERIFY(!root->property("guideOpen").toBool());
    }
    void windows() {
        qmlRegisterType<TextDocument>("MacosDocuments",1,0,"TextDocument");
        qmlRegisterType<TextEditorMetrics>("MacosDocuments",1,0,"TextEditorMetrics");
        qmlRegisterType<TerminalSurface>("MacosTerminal",1,0,"TerminalSurface");
        PlanuxApps services;
        TextEditorPreferences preferences;
        FinderModel finder;
        DesktopInputRouter input;
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("inputRouter", &input);
        engine.addImportPath(QDir::currentPath() + "/linux-desktop/qml");
        engine.rootContext()->setContextProperty("planuxApps", &services);
        engine.rootContext()->setContextProperty("textEditorPreferences", &preferences);
        engine.rootContext()->setContextProperty("fileModel", &finder);
        engine.rootContext()->setContextProperty("assetProvider", QVariantMap{});
        const auto settings = QJsonDocument::fromJson(read("linux-desktop/data/fixtures/settings.json")).object();
        engine.rootContext()->setContextProperty("settingsFixture", settings.toVariantMap());
        QImage pic(120, 80, QImage::Format_RGB32);
        pic.fill(Qt::green);
        const auto path = home + "/a.png";
        QVERIFY(pic.save(path));
        QVERIFY(pic.save(home + "/b.png"));
        QSignalSpy imageRequest(&finder, &FinderModel::imageRequested);
        QVERIFY(finder.openWith(path, "builtin:image-viewer"));
        QCOMPARE(imageRequest.size(), 1);
        QCOMPARE(imageRequest.at(0).first().toString(), path);
        engine.rootContext()->setContextProperty("imagePath", path);
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import QtQuick.Window
import MacosDesktop 1.0
Window {
    id: root
    width: 1050; height: 800; visible: true
    property point contentGlobalOrigin: Qt.point(0, 0)
    property int count: host.editorWindows.length
    property bool loaded: viewer.ready && viewer.siblings.length === 2
    property bool opened: picker.visible && !!picker.browser
    property bool splitOK: terminal.split && terminal.sessionCount === 2
    property int routes: sidebar.allRoutes().length
    SettingsSidebar { id: sidebar; entries: settingsFixture.sections; width: 230; height: parent.height }
    TerminalWindow { id: terminal; parentWindow: root }
    BuiltinMenuCommands { id: commands }
    EditorHost { id: host; parentWindow: root; transitionDock: null }
    ImageViewerWindow { id: viewer; parentWindow: root }
    PlanuxFileDialog { id: picker; parent: root.contentItem }
    FinderTools { id: tools; parent: root.contentItem; browser: fileModel; storage: null }
    Component.onCompleted: {
        host.editText("")
        host.editText("")
        viewer.openImage(imagePath)
        picker.choose(false, "")
        terminal.showTerminal("")
        terminal.toggleSplit()
    }
    function testRotate() { viewer.command("rotate"); return viewer.rotated }
    function testEditor() {
        const w = host.editorWindows[0]
        w.textEditorItem.text = "one two one"
        w.textEditorItem.select(0, 3)
        commands.run("findText", w, w.textEditorItem)
        return w.findNext(false) && w.textEditorItem.selectionStart === 8
    }
    function testTools() {
        picker.reject()
        tools.showMode("search")
        return tools.visible && tools.search
    }
})", QUrl::fromLocalFile(QDir::currentPath() + "/Test.qml"));
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QCOMPARE(root->property("count").toInt(), 2);
        QTRY_VERIFY(root->property("loaded").toBool());
        QVERIFY(root->property("opened").toBool());
        QVERIFY(root->property("splitOK").toBool());
        QVERIFY(root->property("routes").toInt() >= 20);
        QVariant checked;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testEditor", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testTools", Q_RETURN_ARG(QVariant, checked)));
        QVERIFY(checked.toBool());
        QVariant rotated;
        QVERIFY(QMetaObject::invokeMethod(root.data(), "testRotate", Q_RETURN_ARG(QVariant, rotated)));
        QVERIFY(rotated.toBool());
        services.refreshVolumes();
        QTRY_VERIFY(!services.volumes().isEmpty());
    }
};
QTEST_MAIN(AppsTest)
#include "plaos-apps.moc"
