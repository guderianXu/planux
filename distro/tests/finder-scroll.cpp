#include "finder/finder_model.h"
#include "finder/text_document.h"
#include <QGuiApplication>
#include <QClipboard>
#include <QDrag>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QTimer>
#include "finder/finder_clipboard.h"
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTest>

#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (false)
#define WAIT(expr) CHECK(QTest::qWaitFor([&]{ return bool(expr); }, 5000))

// The offscreen platform can finish a drag immediately. Inspect its offer
// at deferred deletion as well as during a native drag loop.
struct DragObserver final : QObject {
    QList<QUrl> urls;
    QString text;
    bool preview=false;
    void record(QDrag *drag) {
        if (!drag || !drag->mimeData()) return;
        urls=drag->mimeData()->urls();
        text=drag->mimeData()->text();
        preview=!drag->pixmap().isNull();
    }
    bool eventFilter(QObject *object,QEvent *event) override {
        if (event->type()==QEvent::DeferredDelete) record(qobject_cast<QDrag*>(object));
        return false;
    }
};

// The offscreen plugin has no native drag loop. Exercise same-view move
// semantics with the exact list the model pins for that loop.
class FinderClipboardProbe {
public:
    static bool drop(FinderModel &model, const QString &path, const QString &folder, bool copy) {
        model.activeDragPaths_={path};
        const bool started=model.dropFiles({QUrl::fromLocalFile(path)},folder,copy);
        model.activeDragPaths_.clear();
        return started;
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName("PlanuxTest");
    qmlRegisterType<TextDocument>("PlaosDocuments", 1, 0, "TextDocument");
    const QString many = QDir::homePath() + "/many", few = QDir::homePath() + "/few";
    CHECK(QDir().mkpath(few + "/Desktop"));
    for (int i = 0; i < 180; ++i)
        CHECK(QDir().mkpath(many + "/folder-" + QString::number(i)));
    FinderModel files;
    QQuickView view;
    view.engine()->addImportPath(QDir::currentPath() + "/linux-desktop/qml");
    view.rootContext()->setContextProperty("files", &files);
    view.setSource(QUrl::fromLocalFile(QDir::currentPath() + "/Harness.qml"));
    CHECK(view.status() == QQuickView::Ready);
    view.show();
    CHECK(QTest::qWaitForWindowExposed(&view));
    qInfo() << "Finder renderer" << view.rendererInterface()->graphicsApi();
    // Real async scans, including an offscreen folder and a duplicate default name.
    auto *editor = view.rootObject()->findChild<QQuickItem *>("finder-new-folder-name");
    CHECK(editor);
    view.requestActivate();
    for (const auto &style : {QString("icon"), QString("list"), QString("columns"), QString("gallery")}) {
        qInfo() << "New folder:" << style;
        const QString base = QDir::homePath() + "/creation-" + style;
        for (int i = 0; i < 80; ++i) CHECK(QDir().mkpath(base + "/dir-" + QString::number(i)));
        CHECK(QDir().mkpath(base + "/未命名文件夹"));
        files.setViewStyle(style);
        CHECK(files.setPath(base));
        WAIT(!files.loading() && files.rowCount() == 81);
        CHECK(files.createFolder());
        WAIT(editor->hasActiveFocus() && editor->isVisible());
        const auto original = files.selectedPath();
        CHECK(original != base + "/未命名文件夹" && QFileInfo(original).isDir());
        CHECK(editor->property("selectedText").toString() == QFileInfo(original).fileName());
        const auto center = editor->mapToScene(editor->boundingRect().center());
        CHECK(QRectF(160, 60, 740, 400).contains(center));
        QTest::keyClick(&view, Qt::Key_X);
        CHECK(editor->property("text").toString() == "x");
        editor->setProperty("text", QString("../outside"));
        QTest::keyClick(&view, Qt::Key_Return);
        WAIT(editor->hasActiveFocus() && !files.errorMessage().isEmpty());
        CHECK(QFileInfo(original).isDir());
        editor->setProperty("text", QString("dir-1"));
        QTest::keyClick(&view, Qt::Key_Return);
        WAIT(editor->hasActiveFocus() && !files.errorMessage().isEmpty());
        CHECK(QFileInfo(original).isDir());
        editor->setProperty("text", QString("项目 资料"));
        QTest::keyClick(&view, Qt::Key_Return);
        WAIT(!files.loading() && !editor->isVisible() && QFileInfo(base + "/项目 资料").isDir());
        CHECK(!QFileInfo::exists(original));
        CHECK(files.createFolder());
        WAIT(editor->hasActiveFocus());
        const auto canceled = files.selectedPath();
        QTest::keyClick(&view, Qt::Key_X);
        QTest::keyClick(&view, Qt::Key_Escape);
        CHECK(!editor->isVisible() && QFileInfo(canceled).isDir() && !QFileInfo::exists(base + "/x"));
    }
    files.setViewStyle("icon");
    const auto filtered = QDir::homePath() + "/creation-filtered";
    CHECK(QDir().mkpath(filtered));
    CHECK(files.setPath(filtered));
    WAIT(!files.loading());
    files.setFilterText("no-match");
    WAIT(!files.loading() && files.rowCount() == 0);
    CHECK(files.createFolder());
    WAIT(editor->hasActiveFocus());
    editor->setProperty("text", QString("过滤中的目录"));
    QTest::keyClick(&view, Qt::Key_Return);
    WAIT(!files.loading() && QFileInfo(filtered + "/过滤中的目录").isDir());
    CHECK(files.filterText() == "no-match");
    files.setFilterText({});
    WAIT(!files.loading());
    CHECK(files.createFolder());
    CHECK(files.setPath(many));
    WAIT(!files.loading() && files.rowCount() == 180);
    QCoreApplication::processEvents();
    CHECK(!editor->isVisible());

    const auto clean = [&] {
        const auto image = view.grabWindow();
        if (image.isNull()) return false;
        for (int y = 0; y < image.height(); ++y) {
            if (y >= 60 && y < 460) continue;
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y) != QColor("#ae244b")) return false;
        }
        return true;
    };
    auto *sidebar = view.rootObject()->findChild<QQuickItem *>("finder-sidebar-scroll");
    CHECK(sidebar);
    auto *scroll = sidebar->property("contentItem").value<QQuickItem *>();
    CHECK(scroll && scroll->property("contentHeight").toReal() > scroll->height());
    CHECK(QMetaObject::invokeMethod(scroll, "flick", Q_ARG(qreal, 0), Q_ARG(qreal, -1200)));
    WAIT(scroll->property("contentY").toReal() > 20);
    CHECK(clean());
    for (const auto &style : {QString("icon"), QString("list"), QString("columns"), QString("gallery")}) {
        files.setViewStyle(style);
        const bool horizontal = style == "gallery";
        const auto name = horizontal ? "finder-gallery-filmstrip"
            : style == "columns" ? "finder-current-column" : "finder-" + style + "-view";
        auto *area = view.rootObject()->findChild<QQuickItem *>(name);
        CHECK(area);
        for (int i = 0; i < 3; ++i) {
            CHECK(files.setPath(many));
            WAIT(!files.loading() && files.rowCount() == 180 && area->property("count").toInt() == 180);
            CHECK(QMetaObject::invokeMethod(area, "flick", Q_ARG(qreal, horizontal ? -3400 : 0),
                                             Q_ARG(qreal, horizontal ? 0 : -3400)));
            WAIT(area->property(horizontal ? "contentX" : "contentY").toReal() > 120);
            CHECK(clean());
            CHECK(files.setPath(few));
            WAIT(!files.loading() && files.rowCount() == 1 && area->property("count").toInt() == 1);
            QTest::qWait(60);
            CHECK(!area->property("moving").toBool());
            CHECK(area->property(horizontal ? "atXBeginning" : "atYBeginning").toBool());
            CHECK(clean());
            if (style == "icon") {
                const auto image = view.grabWindow();
                int blue = 0;
                for (int y = 75; y < 148; ++y)
                    for (int x = 180; x < 300; ++x) {
                        const auto c = image.pixelColor(x, y);
                        if (c.blue() - c.red() > 45) ++blue;
                    }
                CHECK(blue > 500);
            }
        }
        qInfo() << "PASS Finder navigation during flick" << style;
    }
    const auto base=QDir::homePath()+"/transfer";
    const auto src=base+"/A # % ? 中文", dst=base+"/B";
    CHECK(QDir().mkpath(src+"/inside") && QDir().mkpath(dst));
    files.setViewStyle("icon");
    CHECK(files.setPath(base));
    WAIT(!files.loading() && files.rowCount()==2);
    auto *grid=view.rootObject()->findChild<QQuickItem *>("finder-icon-view");
    CHECK(grid);
    auto tile=[&](QString path)->QQuickItem* {
        for (auto *item:grid->property("contentItem").value<QQuickItem*>()->childItems())
            if (item->property("entryPath").toString()==path) return item;
        return nullptr;
    };
    WAIT(tile(src) && tile(dst));
    auto point=[&](QString path){ auto *i=tile(path); return i->mapToScene({i->width()/2,32}).toPoint(); };
    QTest::mouseClick(&view,Qt::LeftButton,{},point(src));
    WAIT(files.isSelected(src));
    QTest::keyClick(&view,Qt::Key_C,Qt::ControlModifier);
    WAIT(app.clipboard()->text()==src);
    const auto offer=FinderClipboard::decode(app.clipboard()->mimeData());
    CHECK(!offer.cut && offer.paths==QStringList{src});
    files.selectIndex(files.indexForPath(dst),true);
    CHECK(files.cutSelection());
    CHECK(app.clipboard()->text()==files.selectedPaths().join('\n'));
    CHECK(FinderClipboard::decode(app.clipboard()->mimeData()).cut);
    files.selectIndex(files.indexForPath(src));
    CHECK(files.copySelection());
    const auto urls=app.clipboard()->mimeData()->urls();
    CHECK(!files.dropFiles(urls,base,false) && !files.dropFiles(urls,src,false));
    CHECK(!files.dropFiles({QUrl("https://example.invalid")},dst,false));
    const auto start=point(src), target=point(dst);
    DragObserver observer;
    app.installEventFilter(&observer);
    QTest::mousePress(&view,Qt::LeftButton,{},start);
    QTest::mouseMove(&view,start+QPoint(2,0));
    CHECK(!view.findChild<QDrag*>() && observer.urls.isEmpty());
    QTimer::singleShot(100,&view,[&]{
        auto *drag=view.findChild<QDrag*>();
        observer.record(drag);
        if (drag) QDrag::cancel();
        QTest::mouseRelease(&view,Qt::LeftButton,{},start+QPoint(30,0));
    });
    QTest::mouseMove(&view,start+QPoint(30,0));
    QTest::qWait(180);
    CHECK(observer.urls==urls && observer.text==src && observer.preview);
    CHECK(QFileInfo::exists(src) && !QFileInfo::exists(dst+"/A # % ? 中文"));
    QMimeData outside;
    outside.setUrls(urls);
    QDragEnterEvent enter(target,Qt::CopyAction,&outside,Qt::LeftButton,{});
    QCoreApplication::sendEvent(&view,&enter);
    CHECK(enter.isAccepted());
    QDropEvent drop(target,Qt::CopyAction,&outside,Qt::LeftButton,{});
    QCoreApplication::sendEvent(&view,&drop);
    CHECK(drop.isAccepted());
    WAIT(!files.transfers()->busy());
    CHECK(QFileInfo::exists(dst+"/A # % ? 中文/inside") && QFileInfo::exists(src+"/inside"));
    const auto moved=base+"/move", copied=base+"/copy";
    CHECK(QDir().mkpath(moved+"/inside") && QDir().mkpath(copied+"/inside"));
    WAIT(files.indexForPath(moved)>=0 && files.indexForPath(copied)>=0);
    CHECK(FinderClipboardProbe::drop(files,copied,dst,true));
    WAIT(!files.transfers()->busy());
    CHECK(QFileInfo::exists(copied+"/inside") && QFileInfo::exists(dst+"/copy/inside"));
    CHECK(FinderClipboardProbe::drop(files,moved,dst,false));
    WAIT(!files.transfers()->busy());
    CHECK(!QFileInfo::exists(moved) && QFileInfo::exists(dst+"/move/inside"));
    qInfo() << "PASS Finder file drag, cancellation, folder drop, text and URI clipboard";
}
