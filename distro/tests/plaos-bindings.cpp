#include "output_bindings.h"
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <cassert>

int main(int argc, char **argv)
{
    QGuiApplication app(argc,argv);
    assert(!OutputBindings::visible({800,0,800,600},{600,70,100,90},20,12,88));
    assert(OutputBindings::visible({800,0,800,600},{600,70,100,90},20,12,88.5));
    assert(OutputBindings::visible({800,0,800,600},{900,611,100,90},20,0));
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        Item {
            property int created: 0
            property int moves: 0
            Repeater {
                model: windows
                delegate: Item {
                    required property var modelData
                    objectName: modelData.title
                    x: modelData.displayGeometry.x
                    width: modelData.displayGeometry.width
                    onXChanged: parent.moves++
                    Component.onCompleted: parent.created++
                }
            }
        }
    )",QUrl());
    if (!component.isReady()) qFatal("%s",qPrintable(component.errorString()));
    int wakes[2]{};
    OutputBindings left(nullptr,[&] { ++wakes[0]; }), right(nullptr,[&] { ++wakes[1]; });
    OutputBindings input(nullptr);
    QQmlContext context(engine.rootContext());
    context.setContextProperty("windows",&right);
    std::unique_ptr<QObject> tree(component.create(&context));
    assert(tree);

    auto add = [&](QObject *w, const char *title, QRect bounds) {
        w->setProperty("title",QString::fromLatin1(title));
        w->setProperty("displayGeometry",bounds);
        input.watch(w);
        left.watch(w,[w] { return OutputBindings::visible({0,0,800,600},
            w->property("displayGeometry").toRect(),20,12); });
        right.watch(w,[w] { return OutputBindings::visible({800,0,800,600},
            w->property("displayGeometry").toRect(),20,12); });
    };
    auto move = [&](QObject *w, int x) {
        w->setProperty("displayGeometry",QRect(x,80,100,90));
        left.dirty(w,OutputBindings::Geometry);
        right.dirty(w,OutputBindings::Geometry);
    };
    auto row = [](OutputBindings &model, int index) {
        return model.data(model.index(index,0),Qt::UserRole).value<QObject *>();
    };
    auto item = [&](const QString &name) -> QQuickItem * {
        for (auto *child : qobject_cast<QQuickItem *>(tree.get())->childItems())
            if (child->objectName() == name) return child;
        return nullptr;
    };

    QObject window, neighbour;
    add(&window,"drag",{100,80,100,90});
    add(&neighbour,"still",{1200,80,100,90});
    left.latch();
    right.latch();
    assert(input.rowCount()==2 && row(input,0)==&window && row(input,1)==&neighbour);
    assert(left.rowCount()==1 && right.rowCount()==1);
    QPointer<QQuickItem> still = item("still");
    assert(still && still->x()==1200 && !item("drag"));
    for (int x=110; x<=600; ++x) move(&window,x);
    left.latch();
    assert(wakes[1]==1 && right.updates==1 && tree->property("created").toInt()==1);
    move(&window,690); // Only the shadow reaches the right viewport.
    right.latch();
    assert(right.rowCount()==2 && row(right,0)->property("title")=="drag");
    auto *drag = item("drag");
    assert(drag && drag->x()==690 && still && item("still")==still);
    const int moves = tree->property("moves").toInt();
    const int requests = wakes[1];
    for (int n=0; n<1000; ++n) {
        move(&window,700+(n%80));
        if (n%10==0) left.latch();
    }
    assert(drag->x()==690 && wakes[1]==requests+1);
    assert(right.coalesced==999 && row(left,0)->property("displayGeometry").toRect().x()==730);
    right.latch();
    assert(drag->x()==739 && tree->property("moves").toInt()==moves+1);
    assert(tree->property("created").toInt()==2 && item("still")==still);
    move(&window,1000);
    left.latch();
    assert(!left.rowCount() && item("drag")==drag);
    right.latch();
    move(&window,300);
    right.latch();
    assert(right.rowCount()==1 && !item("drag") && item("still")==still);
    auto *closing = new QObject;
    add(closing,"closing",{915,60,75,55});
    right.latch();
    assert(item("closing"));
    move(closing,930);
    delete closing;
    right.latch();
    assert(right.rowCount()==1 && !item("closing") && item("still")==still);
    assert(input.rowCount()==2);

    OutputSyncQueue ready;
    QString order;
    auto *unplugged = new QObject;
    ready.enqueue(&left,[&] { order += 'L'; });
    ready.enqueue(unplugged,[&] { order += '!'; });
    ready.enqueue(&right,[&] { order += 'R'; });
    delete unplugged;
    QMetaObject::invokeMethod(&app,[&] { order += 'I'; },Qt::QueuedConnection);
    for (int i=0; i<4; ++i) QCoreApplication::processEvents();
    assert(order=="LIR");
    qInfo("Per-output QML passed: 1000 moves coalesced to one, stable delegates, shadow, seam, removal, input between syncs, unplug");
}
