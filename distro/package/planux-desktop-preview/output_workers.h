#pragma once
#include "output_device.h"
#include "output_color_pass.h"
#include "../rendering/vulkan_output_contract.h"
#include <QVulkanInstance>
#include <QThread>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <map>
#include <memory>
#include <vector>

namespace DisplayGpu {
class QuickScene;
struct Target {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiRenderBuffer> depth;
    std::unique_ptr<QRhiRenderPassDescriptor> pass;
    std::unique_ptr<QRhiTextureRenderTarget> target;
    bool create(QRhi *rhi, QSize size, const PlaosVulkanOutputFrame *output = nullptr, bool withDepth = false) {
        const bool bgra = output && output->format == VK_FORMAT_B8G8R8A8_UNORM;
        if (output && !bgra && output->format != VK_FORMAT_R8G8B8A8_UNORM) return false;
        texture.reset(rhi->newTexture(bgra ? QRhiTexture::BGRA8 : QRhiTexture::RGBA8, size, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (output) {
            if (!texture->createFrom({quint64(quintptr(output->image)), int(output->initial_layout)}))
                return false;
        } else {
            if (!texture->create()) return false;
        }
        if (!output || withDepth) {
            depth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, 1));
            if (!depth->create()) return false;
        }
        target.reset(rhi->newTextureRenderTarget(
            QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()), depth.get())));
        pass.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(pass.get());
        return target->create();
    }
};

// Only POD handles and immutable copies cross the QRhi thread boundary.
struct Job {
    PlaosVulkanOutputFrame frame{};
    QRhiTexture::NativeTexture scene{};
    VkSemaphore ready{};
    QSize upright;
    QVariantList views;
    QByteArray lut;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    QString error;
};

class Worker {
    friend class QuickScene;
    struct Storage {
        Target output;
        OutputColor::Pass shader;
    };
    QThread thread;
    QObject *context = nullptr;
    std::unique_ptr<QRhi> rhi;
    std::map<quint64, Storage> slotsByImage;
    // Only the producer thread accesses this map, before posting the job.
    std::map<quint64, VkSemaphore> sceneReady;
    VkDevice device{};
    VkQueue producer{}, consumer{};
    unsigned index = 0;

    bool signalScene(Job &job) {
        auto &ready = sceneReady[job.frame.storage_id];
        if (!ready) {
            VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            if (vkCreateSemaphore(device, &info, nullptr, &ready) != VK_SUCCESS) return false;
        }
        job.ready = ready;
        VkSubmitInfo signal{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        signal.signalSemaphoreCount = 1;
        signal.pSignalSemaphores = &ready;
        std::lock_guard lock(queueLock(0));
        return vkQueueSubmit(producer, 1, &signal, {}) == VK_SUCCESS;
    }

    bool draw(Job &job) {
        Q_ASSERT(QThread::currentThread() == &thread);
        const auto &f = job.frame;
        auto &slot = slotsByImage[f.storage_id];
        if (!slot.output.texture) {
            if (!slot.output.create(rhi.get(), QSize(f.extent.width, f.extent.height), &f)) return false;
        }
        auto &dst = slot.output;
        dst.texture->setNativeLayout(f.initial_layout);
        if (!slot.shader.prepare(rhi.get(), dst.target.get(), nullptr, job.lut,
                                 job.upright, job.views, job.scene.object, job.scene.layout)) return false;
        QRhiCommandBuffer *cb = nullptr;
        if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) return false;
        slot.shader.record(cb, dst.target.get());

        // QRhi's wait stage is COLOR_ATTACHMENT_OUTPUT, too late for sampling.
        // Wait before the whole consumer command buffer, including transitions.
        // Each signal/wait pair belongs to a single acquired scanout slot.
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo wait{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        wait.waitSemaphoreCount = 1;
        wait.pWaitSemaphores = &job.ready;
        wait.pWaitDstStageMask = &stage;
        {
            std::lock_guard lock(queueLock(index));
            if (vkQueueSubmit(consumer, 1, &wait, {}) != VK_SUCCESS ||
                rhi->endOffscreenFrame() != QRhi::FrameOpSuccess) return false;
        }
        job.layout = VkImageLayout(dst.texture->nativeTexture().layout);
        return job.layout != VK_IMAGE_LAYOUT_UNDEFINED;
    }
public:
    Worker() = default;
    Worker(const Worker &) = delete;
    bool start(const QString &name, QVulkanInstance *instance,
               const QRhiVulkanNativeHandles &scene, unsigned queueIndex) {
        index = queueIndex;
        device = scene.dev;
        producer = scene.gfxQueue;
        context = new QObject;
        thread.setObjectName(QStringLiteral("Plaos-") + name);
        context->moveToThread(&thread);
        QObject::connect(&thread, &QThread::finished, context, &QObject::deleteLater);
        thread.start();
        QMetaObject::invokeMethod(context, [&, this] {
            QRhiVulkanNativeHandles imported;
            imported.physDev = scene.physDev;
            imported.dev = device;
            imported.gfxQueueFamilyIdx = scene.gfxQueueFamilyIdx;
            imported.gfxQueueIdx = index;
            QRhiVulkanInitParams init;
            init.inst = instance;
            std::lock_guard lock(queueLock(index));
            rhi.reset(QRhi::create(QRhi::Vulkan, &init, {}, &imported));
            if (rhi) consumer = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles())->gfxQueue;
        }, Qt::BlockingQueuedConnection);
        return consumer != VK_NULL_HANDLE;
    }
    VkQueue queue() const { return consumer; }
    unsigned queueIndex() const { return index; }
    // Completion posts back to the GUI. Never wait for the GUI from this thread.
    template<class Done> void submit(std::shared_ptr<Job> job, Done done) {
        // Signal in producer order, before it can start the next monitor.
        // A slow consumer must never enqueue a dependency on a later scene.
        if (!signalScene(*job)) {
            job->error = QStringLiteral("Vulkan scene handoff failed");
            done();
            return;
        }
        QMetaObject::invokeMethod(context, [this, job, done] {
            if (!draw(*job)) job->error = QStringLiteral("Vulkan output rendering failed");
            done();
        }, Qt::QueuedConnection);
    }
    ~Worker() {
        if (!context) return;
        QMetaObject::invokeMethod(context, [this] {
            std::lock_guard lock(queueLock(index));
            if (rhi) rhi->finish();
            for (auto &[id, ready] : sceneReady)
                if (ready) vkDestroySemaphore(device, ready, nullptr);
            slotsByImage.clear();
            rhi.reset();
        }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
    }
};

struct Outputs {
    std::vector<std::unique_ptr<Worker>> workers;
    // This map is accessed exclusively on the Qt Quick scene thread. A
    // texture lives as long as its matching scanout slot and is not written
    // again until QPA retires the preceding release fence and KMS usage.
    std::map<quint64, Target> scenes;
    Target *scene(QRhi *rhi, quint64 storage, QSize size) {
        auto &src = scenes[storage];
        if (!src.texture && !src.create(rhi, size)) return nullptr;
        src.texture->setNativeLayout(VK_IMAGE_LAYOUT_UNDEFINED); // full redraw
        return &src;
    }
    void drain() {
        workers.clear();
        scenes.clear();
    }
};
}
