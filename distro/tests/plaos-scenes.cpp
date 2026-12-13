// Block a real Qt Quick render before submission, including on a one-queue ICD.
#include "output_scene.h"
#include "output_bindings.h"
#include "output_occlusion.h"
#include "direct_scanout.h"
#include <QGuiApplication>
#include <QSemaphore>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <cassert>

using namespace DisplayGpu;

class FullscreenProbe final : public QQuickItem {
public:
    explicit FullscreenProbe(QQuickItem *parent) : QQuickItem(parent) {
        setSize({80,60});
        setFlag(ItemHasContents);
    }
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        delete old;
        auto *p = DirectScanout::current;
        assert(p);
        p->item = this;
        return p->marker = new DirectScanout::Marker;
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc,argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QVulkanInstance instance;
    instance.setApiVersion(QVersionNumber(1,2));
    instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    assert(instance.create());
    QRhiVulkanInitParams init;
    init.inst = &instance;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::Vulkan,&init));
    assert(rhi);
    auto *native = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    QQmlEngine engine;
    QQmlComponent desktop(&engine);
    desktop.setData(R"(
        import QtQuick
        Rectangle {
            anchors.fill: parent
            property color background: "red"
            color: background
            Repeater {
                model: compositorSceneWindows
                delegate: Rectangle {
                    required property var modelData
                    x: modelData.displayGeometry.x
                    y: modelData.displayGeometry.y
                    width: modelData.displayGeometry.width
                    height: modelData.displayGeometry.height
                    color: "blue"
                }
            }
        }
    )", QUrl());
    if (!desktop.isReady()) qFatal("%s", qPrintable(desktop.errorString()));

    for (int pass=0; pass<2; ++pass) {
        Target dst[2];
        Worker workers[2];
        QSemaphore ready, blocked, resume, done[2];
        QImage images[2];
        QThread *threads[2]{};
        QObject spanning;
        spanning.setProperty("displayGeometry",QRect(70,20,20,20));
        std::shared_ptr<Job> jobs[2];
        std::unique_ptr<QuickScene> views[2];
        QQuickItem *items[2];
        for (int i : {0,1}) {
            assert(workers[i].start(QString::number(i),&instance,*native,0));
            const QSize pixels = i ? QSize(90,120) : QSize(80,60);
            assert(dst[i].create(rhi.get(),pixels));
            auto job = jobs[i] = std::make_shared<Job>();
            job->frame.storage_id = i+1;
            job->frame.image = VkImage(quintptr(dst[i].texture->nativeTexture().object));
            job->frame.extent = {uint32_t(pixels.width()),uint32_t(pixels.height())};
            job->frame.format = VK_FORMAT_R8G8B8A8_UNORM;
            job->upright = i ? pixels.transposed() : pixels;
            if (i) job->views.append(QVariantMap{{"source",QRect(QPoint(),job->upright)},
                {"target",QRect(QPoint(),pixels)},{"rotation",90}});
            auto &scene = views[i];
            scene = std::make_unique<QuickScene>(workers[i]);
            assert(scene->initialize(&instance,{160,60}));
            auto *context = new QQmlContext(engine.rootContext(),scene->view());
            scene->bindings = new OutputBindings(scene->view(),[] {});
            scene->bindings->watch(&spanning,[] { return true; });
            scene->bindings->latch();
            context->setContextProperty("compositorSceneWindows",scene->bindings);
            context->setContextProperty("compositorSceneReplica",bool(i));
            context->setContextProperty("compositorSceneViewport",QRect(i*80,0,80,60));
            items[i] = qobject_cast<QQuickItem *>(desktop.beginCreate(context));
            assert(items[i]);
            items[i]->setParent(scene->view()->contentItem());
            items[i]->setParentItem(scene->view()->contentItem());
            desktop.completeCreate();
            assert(!desktop.isError());
            QObject::connect(scene->view(), &QQuickWindow::beforeRendering, scene.get(), [&,i] {
                if (!pass && !i && !threads[i]) {
                    blocked.release();
                    resume.acquire();
                }
                threads[i] = QThread::currentThread();
            }, Qt::DirectConnection);
        }
        assert(views[0]->device()!=views[1]->device());
        auto dispatch = [&](int i, QColor background, bool capture=true) {
            assert(items[i]->setProperty("background",background));
            views[i]->prepare(jobs[i],[&] { ready.release(); });
            assert(ready.tryAcquire(1,5000) && jobs[i]->error.isEmpty());
            views[i]->bindings->latch();
            Occlusion::Scene coverage;
            views[i]->synchronize([&](QQuickWindow *window) {
                coverage = Occlusion::capture(window,true,{i*80,0,80,60},!i);
            });
            views[i]->render(jobs[i], {i*80,0,80,60},capture,[&,i](QImage image) {
                images[i] = std::move(image);
                done[i].release();
            },[&,i,coverage] {
                assert(QThread::currentThread()!=app.thread() && coverage.root);
                if (pass && !i && !threads[i]) {
                    blocked.release();
                    resume.acquire();
                }
                Occlusion::apply(coverage);
            });
        };
        auto check = [&](int i, QColor background) {
            assert(done[i].tryAcquire(1,5000) && jobs[i]->error.isEmpty());
            assert(jobs[i]->layout!=VK_IMAGE_LAYOUT_UNDEFINED);
            jobs[i]->frame.initial_layout = jobs[i]->layout;
            const auto &image = images[i];
            assert(image.size()==jobs[i]->upright && image.pixelColor(1,1)==background);
            assert(image.pixelColor(i ? 14 : 70,image.height()/2)==Qt::blue);
            assert(image.pixelColor(i ? 15 : 69,image.height()/2)==background);
        };
        // Simulate an accepted primary flip. No beforeRendering signal on
        // that head while the scaled, rotated peer draws three distinct frames.
        {
            auto &primary = *views[0];
            FullscreenProbe surface(primary.view()->contentItem());
            primary.prepare(jobs[0],[&] { ready.release(); });
            assert(ready.tryAcquire(1,5000) && jobs[0]->error.isEmpty());
            primary.renderControl()->polishItems();
            DirectScanout::Probe probe;
            probe.viewport = QRect(0,0,80,60);
            primary.syncOnWorker([&] {
                QScopedValueRollback<DirectScanout::Probe *> scope(DirectScanout::current,&probe);
                primary.renderControl()->sync();
                assert(DirectScanout::unobstructed(primary.view(),probe.marker,probe.viewport));
            });
            primary.cancel();
            for (QColor color : {Qt::magenta,Qt::green,Qt::yellow}) {
                dispatch(1,color);
                check(1,color);
            }
            assert(!threads[0] && threads[1]);
        }
        dispatch(0,Qt::red);
        assert(blocked.tryAcquire(1,5000));
        // GUI bindings and layout on the other display must still progress.
        for (int n=0; n<200; ++n) {
            spanning.setProperty("displayGeometry",QRect(70,n%2 ? 21 : 0,20,20));
            views[1]->bindings->dirty(&spanning,OutputBindings::Geometry);
        }
        for (QColor color : {Qt::green,Qt::cyan,Qt::yellow}) {
            dispatch(1,color);
            check(1,color);
        }
        assert(views[1]->bindings->coalesced==199 && views[1]->bindings->updates==2);
        assert(images[1].pixelColor(1,30)!=Qt::blue && images[1].pixelColor(1,33)==Qt::blue);
        resume.release();
        check(0,Qt::red);
        assert(threads[0]!=threads[1] && threads[0]!=app.thread() && threads[1]!=app.thread());
        // This test has one fake scanout slot per head. In production QPA
        // only returns a slot after the release fence and KMS retirement.
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence retired[2]{};
        for (auto &fence : retired)
            assert(vkCreateFence(native->dev,&fenceInfo,nullptr,&fence)==VK_SUCCESS);
        for (int i=0; i<10; ++i) {
            // Ordinary frames return without a synchronous readback.
            dispatch(0,Qt::green,false);
            dispatch(1,Qt::red,false);
            for (int j : {0,1}) {
                assert(done[j].tryAcquire(1,5000) && images[j].isNull());
                assert(jobs[j]->error.isEmpty() && jobs[j]->layout!=VK_IMAGE_LAYOUT_UNDEFINED);
                jobs[j]->frame.initial_layout = jobs[j]->layout;
                std::lock_guard guard(queueLock(workers[j].queueIndex()));
                assert(vkQueueSubmit(workers[j].queue(),0,nullptr,retired[j])==VK_SUCCESS);
            }
            for (int j : {1,0}) {
                assert(vkWaitForFences(native->dev,1,&retired[j],VK_TRUE,5'000'000'000ULL)==VK_SUCCESS);
                assert(vkResetFences(native->dev,1,&retired[j])==VK_SUCCESS);
                dispatch(j,j ? Qt::cyan : Qt::yellow);
            }
            check(0,Qt::yellow);
            check(1,Qt::cyan);
        }
        for (auto fence : retired) vkDestroyFence(native->dev,fence,nullptr);
        // Retire one view during drawing and the other with an open frame.
        dispatch(0,Qt::red);
        views[1]->prepare(jobs[1],[&]{ ready.release(); });
        views[0].reset();
        views[1].reset();
        assert(ready.tryAcquire(1));
        check(0,Qt::red);
    }
    qInfo("Qt Quick/Vulkan scenes passed: simulated direct scanout, blocked pre-draw, independent frames, seam, 1.5x, rotation, teardown and reconnect");
}
