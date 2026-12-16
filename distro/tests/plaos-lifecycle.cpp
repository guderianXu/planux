#include "application_lifecycle.h"
#include <QProcess>
#include <cassert>
#include <iostream>

using namespace AppLife;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--type=renderer")) {
        std::cout << "ready" << std::endl;
        sleep(10);
        return 0;
    }

    const Windows empty({});
    const Windows shown({QVariantMap{{"mapped",true}}});
    const Windows hidden({QVariantMap{{"minimized",true}}});
    const Windows stalled({QVariantMap{{"unresponsive",true}}});
    const Windows unmapped({QVariantMap{{"mapped",false}}});
    assert(phase(empty,false,false,true,false,false,false) == "starting");
    assert(phase(unmapped,false,false,false,true,true,false) == "loading");
    assert(phase(shown,false,false,false,true,true,false) == "running");
    assert(phase(hidden,false,false,false,false,true,false) == "hidden");
    assert(phase(stalled,false,false,false,false,true,false) == "unresponsive");
    assert(phase(empty,false,false,false,false,true,false) == "background");
    assert(phase(shown,false,true,false,false,true,false) == "renderer-crashed");
    assert(phase(stalled,true,true,false,false,true,false) == "quitting");
    assert(phase(empty,false,false,false,false,false,false) == "exited");
    assert(phase(empty,false,false,false,false,false,true) == "unknown");

    assert(roleFor("WebKitWebProcess", {}) == Role::Renderer);
    assert(roleFor("WebKitNetworkProcess", {}) == Role::Service);
    assert(roleFor("verge-mihomo", {}) == Role::Service);
    assert(roleFor("electron", {"--type=gpu-process"}) == Role::Graphics);
    assert(roleFor("electron", {"--type=utility"}) == Role::Service);
    assert(roleFor("electron", {"--type=renderer-test"}) == Role::Helper);
    assert(!parseStat("bad").ticks.has_value());
    const auto zombie = [](int code) {
        QList<QByteArray> fields(50, "0");
        fields[0] = "Z";
        fields[1] = "200";
        fields[19] = "3";
        fields[49] = QByteArray::number(code);
        return parseStat("300 (a) name) " + fields.join(' '));
    };
    assert(zombie(SIGSEGV).fatalSignal == SIGSEGV);
    assert(!zombie(SIGTERM).fatalSignal);
    assert(!zombie(1 << 8).fatalSignal);

    Tracker tracker;
    const QHash<qint64,qulonglong> roots{{100,1}};
    Samples tree{{100,{1,"/app",0,0,0,Role::Helper,{200,400,500}}},
                 {200,{2,"/zygote",100,0,0,Role::Helper,{300}}},
                 {300,{3,"/electron",200,0,0,Role::Renderer}},
                 {400,{4,"/service",100,0,0,Role::Service}},
                 {500,{5,"/unrelated",900,0,0,Role::Renderer}}};
    tracker.update(tree, roots);
    assert(tracker.members.size() == 3);
    assert(tracker.members[100].role == Role::Main);
    assert(tracker.members[300].role == Role::Renderer);
    assert(tracker.members[400].role == Role::Service);
    const auto live = tree;
    tree.remove(300);
    tracker.update(tree, roots);
    assert(!tracker.members[300].confirmed && tracker.crash.isEmpty());
    tree[300] = zombie(0);
    tracker.update(tree, roots);
    assert(!tracker.members.contains(300) && tracker.crash.isEmpty());
    tracker.update(live, roots);
    tree[300] = zombie(SIGSEGV);
    tree[300].exitedTicks = 10;
    tracker.update(tree, roots);
    assert(tracker.crash.isEmpty());
    tracker.update(live, roots);
    tree[300] = zombie(SIGSEGV);
    tracker.update(tree, roots);
    assert(tracker.crash.contains("300"));
    tree[200].children = {600};
    tree[600] = {6,"/electron",200,0,0,Role::Renderer};
    tracker.update(tree, roots);
    assert(tracker.crash.isEmpty() && tracker.members.contains(600));
    tracker.update({{100,{99,"/reused"}},{400,{0,{}}},{600,{0,{}}}}, roots);
    assert(tracker.members.isEmpty());

    QProcess renderer;
    renderer.start(app.applicationFilePath(), {"--type=renderer","--private=test-marker"});
    assert(renderer.waitForStarted() && renderer.waitForReadyRead());
    const auto parent = app.applicationPid();
    const auto child = renderer.processId();
    const auto samples = sampleTree({parent}, [] { return false; });
    tracker.update(samples, {{parent,samples.value(parent).ticks.value()}});
    assert(tracker.members.contains(child) && tracker.members[child].role == Role::Renderer);
    for (const auto &item : tracker.processes())
        assert(!item.toMap().value("name").toString().contains("test-marker"));
    renderer.terminate();
    assert(renderer.waitForFinished());
    tracker.update(sampleTree({child}, [] { return false; }), {});
    assert(!tracker.members.contains(child) && tracker.crash.isEmpty());
    std::cout << "Application lifecycle and process tree passed\n";
}
