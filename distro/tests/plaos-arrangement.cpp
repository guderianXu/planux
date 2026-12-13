#include "display_settings.h"
#include "display_layout.h"
#include <QGuiApplication>
#include <QJsonArray>
#include <QQmlEngine>
#include <QQuickView>
#include <QQuickItem>
#include <QMouseEvent>
#include <cassert>

static void write(const QString &path, QByteArray data)
{
    QFile file(path);
    assert(file.open(QFile::WriteOnly) && file.write(data) == data.size());
}

static void publish(QVariantList heads, bool active = true)
{
    QJsonArray array;
    for (const auto &entry : heads) {
        auto o = QJsonObject::fromVariantMap(entry.toMap());
        o["active"] = active;
        o["presentedFrames"] = active ? 4 : 0;
        array.append(o);
    }
    write("plaos/platform.json", QJsonDocument(QJsonObject{{"outputs",array}}).toJson());
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    DisplaySettings editor(true);
    auto head = [](QString name, int x) {
        return QVariantMap{{"name", name}, {"width",1920}, {"height",1080}, {"pixelWidth",1920},
            {"pixelHeight",1080}, {"x",x}, {"y",0}, {"primary",x==0}, {"scale",1.0}, {"rotation",0},
            {"refreshHz",144}, {"requestedHz",0}, {"refreshRates",QVariantList{59.94,144}},
            {"vrrCapable",x!=0},{"vrr",false},{"vrrEnabled",false},
            {"displayId",x==0 ? "panel" : "monitor"}, {"setupId","dock"}};
    };
    const QVariantList original{head("card0-A",0), head("card1-B",1920)};
    publish(original);
    QQuickView view;
    view.engine()->addImportPath(QDir::currentPath());
    view.setInitialProperties({{"editor",QVariant::fromValue(&editor)},{"width",520}});
    view.setSource(QUrl::fromLocalFile(QDir::current().absoluteFilePath("DisplayArrangement.qml")));
    assert(view.status() == QQuickView::Ready);
    view.show();
    app.processEvents();
    assert(editor.outputs().size()==2 && view.rootObject()->height() > 300);
    const auto *root = view.rootObject();
    const double factor = root->property("factor").toDouble();
    const QPointF start(260 + 960 * factor, 12 + 26 + 10 + 87);
    const QPointF end(260 - 960 * factor, start.y() + factor * 1080);
    auto mouse = [&](QEvent::Type type, QPointF p) {
        QMouseEvent event(type, p, p, view.mapToGlobal(p), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QGuiApplication::sendEvent(&view,&event);
    };
    mouse(QEvent::MouseButtonPress, start);
    mouse(QEvent::MouseMove, end);
    mouse(QEvent::MouseButtonRelease, end);
    assert(editor.dirty() && editor.outputs()[1].toMap()["y"].toInt() == 1080);
    editor.arrange();
    assert(!editor.dirty());
    editor.transform(1,1.5,90);
    assert(editor.outputs()[1].toMap()["width"].toInt()==720);
    editor.moveOutput(1,-720,0);
    editor.primary(1);
    assert(editor.outputs()[0].toMap()["x"].toInt()==720);
    editor.toggleVrr(0);
    assert(!editor.outputs()[0].toMap()["vrr"].toBool());
    editor.toggleVrr(1);
    editor.cycleRate(1);
    assert(editor.outputs()[1].toMap()["requestedHz"].toDouble()==59.94);
    const auto draft = editor.outputs();
    editor.refresh();
    assert(editor.outputs()==draft);
    QDir().mkpath(".config/planux");
    const QString file = ".config/planux/displays.json";
    const QByteArray old = R"({"outputs":{"card2-USB":{"scale":2},"card0-A":{"other":42}}})";
    write(file,old);
    editor.apply();
    assert(editor.seconds() && !editor.ready() && PlanuxDisplay::readProfile()!=old);
    editor.keep();
    assert(editor.seconds());
    publish(draft,false);
    editor.refresh();
    assert(!editor.ready());
    QFile preview("plaos/displays-preview.json");
    assert(preview.open(QFile::ReadWrite));
    assert(preview.setFileTime(QDateTime::currentDateTime().addSecs(-25),QFileDevice::FileModificationTime));
    preview.close();
    assert(PlanuxDisplay::readProfile()==old);
    editor.reset();
    publish(original);
    editor.refresh();
    editor.transform(1,1.5,90);
    editor.moveOutput(1,-720,0);
    editor.primary(1);
    editor.toggleVrr(1);
    editor.cycleRate(1);
    editor.apply();
    auto rejected = draft[1].toMap();
    rejected["vrrEnabled"] = false;
    publish({draft[0],rejected});
    editor.refresh();
    assert(!editor.ready() && !editor.message().isEmpty());
    publish({draft[1],draft[0]});
    editor.refresh();
    assert(editor.ready());
    editor.keep();
    assert(!editor.dirty() && !editor.seconds() && !preview.exists());
    const auto profiles = QJsonDocument::fromJson(PlanuxDisplay::readProfile()).object()["outputs"].toObject();
    assert(profiles["card1-B"]["primary"].toBool() && profiles["card1-B"]["rotation"].toInt()==90);
    assert(profiles["card2-USB"]["scale"].toInt()==2 && profiles["card0-A"]["other"].toInt()==42);
    const auto stored = PlanuxDisplay::readProfile();
    const auto dock = QJsonDocument::fromJson(stored).object().value("setups")["dock"]["monitor"];
    assert(dock["refreshHz"].toDouble()==59.94 && dock["vrr"].toBool());
    editor.arrange();
    editor.apply();
    publish(editor.outputs());
    write(file,old);
    editor.keep();
    assert(PlanuxDisplay::readProfile()==old && !editor.seconds() && !preview.exists());
    publish(draft);
    editor.refresh();
    editor.arrange();
    editor.apply();
    assert(editor.seconds());
    publish({original[0]});
    editor.refresh();
    assert(editor.outputs().size()==1 && !editor.seconds() && !preview.exists());
    write(file,stored);
    auto solo = original[0].toMap();
    solo["setupId"] = "laptop";
    publish({solo});
    editor.refresh();
    editor.transform(0,1.25,0);
    editor.apply();
    publish(editor.outputs());
    editor.keep();
    const auto setups = QJsonDocument::fromJson(PlanuxDisplay::readProfile()).object().value("setups");
    assert(setups["laptop"]["panel"]["scale"].toDouble()==1.25 && setups["dock"]["monitor"]==dock);
    qInfo("QML drag, transforms, refresh selection, VRR rejection, preview, setup memory and unplug passed");
}
