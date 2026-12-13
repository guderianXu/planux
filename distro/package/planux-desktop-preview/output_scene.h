#pragma once
#include "output_workers.h"
#include "output_view.h"
#include "direct_scanout.h"
#include "../rendering/readback_image.h"
#include <QQuickGraphicsDevice>
#include <QQuickItem>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QtQuick/private/qquickitem_p.h>
#include <QCoreApplication>
#include <QPointer>
#include <functional>

class OutputBindings;
namespace DisplayGpu {
// A QQuickItem tree is owned by the GUI thread, its scene graph and QRhi by
// this display's worker. Only sync() runs with the GUI thread blocked.
class QuickScene final : public QObject {
    Worker &worker;
    QQuickRenderControl control;
    QQuickWindow window{&control};
    bool open = false, initialized = false, mapped = false;
    QSGTransformNode *root = nullptr;
    Worker::Storage *slot = nullptr;
    std::unique_ptr<DirectScanout::OverlayHistory> history;
    bool observeOverlay = false;
    void blocking(std::function<void()> fn) {
        QMetaObject::invokeMethod(worker.context, std::move(fn), Qt::BlockingQueuedConnection);
    }
    void close() {
        if (!open) return;
        std::lock_guard lock(queueLock(worker.index));
        control.endFrame();
        open = false;
    }
public:
    OutputBindings *bindings = nullptr; // owned by the GUI window
    explicit QuickScene(Worker &owner) : worker(owner) {}
    QQuickWindow *view() { return &window; }
    QQuickRenderControl *renderControl() { return &control; }
    QRhi *device() const { return worker.rhi.get(); }
    QObject *renderContext() const { return worker.context; }
    void enableOverlay(bool enabled) { observeOverlay = enabled; }
    bool unchangedForOverlay(const DirectScanout::Probe &probe) {
        return history && history->unchanged(&window, probe);
    }
    bool initialize(QVulkanInstance *instance, QSize desktop) {
        window.setVulkanInstance(instance);
        window.setGraphicsDevice(QQuickGraphicsDevice::fromRhi(worker.rhi.get()));
        window.resize(desktop);
        window.contentItem()->setSize(desktop);
        window.contentItem()->setClip(true);
        window.setColor(Qt::transparent);
        control.prepareThread(&worker.thread);
        blocking([this] {
            std::lock_guard lock(queueLock(worker.index));
            initialized = control.initialize() && control.rhi() == worker.rhi.get();
        });
        return initialized;
    }
    // All callbacks from the worker only enqueue messages to a GUI receiver.
    void prepare(std::shared_ptr<Job> job, std::function<void()> ready) {
        QMetaObject::invokeMethod(worker.context, [this, job, ready=std::move(ready)] {
            auto *rhi = worker.rhi.get();
            auto &frame = job->frame;
            slot = &worker.slotsByImage[frame.storage_id];
            auto &dst = slot->output;
            const QSize size(frame.extent.width,frame.extent.height);
            if (!dst.texture && !dst.create(rhi, size, &frame, true)) {
                job->error = QStringLiteral("Failed to import display scene target");
                ready(); return;
            }
            dst.texture->setNativeLayout(frame.initial_layout);
            mapped = !job->views.isEmpty() || !job->lut.isEmpty();
            if (mapped && !slot->shader.prepare(rhi, dst.target.get(), dst.depth.get(),
                                                 job->lut, job->upright, job->views)) {
                job->error = QStringLiteral("Failed to prepare display transform");
                ready(); return;
            }
            auto *target = mapped ? slot->shader.sceneTarget() : dst.target.get();
            window.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target));
            control.beginFrame();
            open = control.commandBuffer() != nullptr;
            if (!open) job->error = QStringLiteral("Failed to begin display scene");
            ready();
        }, Qt::QueuedConnection);
    }
    void syncOnWorker(const std::function<void()> &sync) {
        blocking([this,&sync] {
            sync();
            root = QQuickItemPrivate::get(window.contentItem())->itemNodeInstance;
        });
    }
    void synchronize(const std::function<void(QQuickWindow *)> &afterSync) {
        control.polishItems();
        syncOnWorker([&] {
            control.sync();
            if (afterSync) afterSync(&window);
        });
    }
    void render(std::shared_ptr<Job> job, QRect logical, bool capture,
                std::function<void(QImage)> done, std::function<void()> beforeDraw = {}) {
        QMetaObject::invokeMethod(worker.context, [this,job,logical,capture,done=std::move(done),
                                                  beforeDraw=std::move(beforeDraw)] {
            if (!root) {
                close();
                job->error = QStringLiteral("Missing display scene root");
                done({}); return;
            }
            if (beforeDraw) beforeDraw();
            renderOutputView(&control, root, logical, job->upright);
            auto *commands = control.commandBuffer();
            if (mapped) slot->shader.record(commands, slot->output.target.get());
            auto *texture = slot->output.texture.get();
            QRhiReadbackResult result;
            if (capture) {
                auto *batch = worker.rhi->nextResourceUpdateBatch();
                batch->readBackTexture(QRhiReadbackDescription(mapped ? slot->shader.sceneTexture() : texture), &result);
                commands->resourceUpdate(batch);
            }
            close();
            // Observe only completed, ordinary scene draws. The temporary
            // output transform has already been restored at this point.
            if (observeOverlay && !mapped && !capture) {
                if (!history) history = std::make_unique<DirectScanout::OverlayHistory>();
                history->composited(&window);
            } else history.reset();
            QImage image;
            if (capture) {
                std::lock_guard lock(queueLock(worker.index));
                if (worker.rhi->finish() != QRhi::FrameOpSuccess)
                    job->error = QStringLiteral("Display readback failed");
                const auto format = !mapped && texture->format() == QRhiTexture::BGRA8
                    ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
                image = ReadbackImage::take(std::move(result.data), result.pixelSize, format);
            }
            job->layout = VkImageLayout(texture->nativeTexture().layout);
            done(std::move(image));
        }, Qt::QueuedConnection);
    }
    void cancel() { blocking([this] { close(); }); }
    ~QuickScene() override {
        if (!initialized) return;
        blocking([this] {
            close();
            history.reset();
            std::lock_guard lock(queueLock(worker.index));
            worker.rhi->finish();
            window.setRenderTarget({});
        });
        // Tear down views on the GUI thread before invalidating their QRhi.
        const auto items = window.contentItem()->childItems();
        for (auto *item : items) delete item;
        blocking([this] {
            control.invalidate();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        });
        blocking([] {});
    }
};
}
