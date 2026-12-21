#include "finder/finder_model.h"
#include "finder/text_document.h"
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTest>

#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (false)
#define WAIT(expr) CHECK(QTest::qWaitFor([&]{ return bool(expr); }, 5000))

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName("PlanuxTest");
    qmlRegisterType<TextDocument>("MacosDocuments", 1, 0, "TextDocument");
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
}
