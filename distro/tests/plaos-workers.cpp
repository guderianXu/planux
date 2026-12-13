// Use actual Vulkan textures as substitutes for the two KMS scanout buffers.
#include "output_workers.h"
#include <QGuiApplication>
#include <QImage>
#include <QSemaphore>
#include <cassert>

using namespace DisplayGpu;

int main(int argc, char **argv)
{
    QGuiApplication app(argc,argv);
    assert(queueFor(0,3,2)==1 && queueFor(1,3,2)==2);
    assert(queueFor(0,2,2)==0 && queueFor(1,2,2)==1 && queueFor(2,2,3)==0);
    assert(queueFor(0,1,2)==0 && queueFor(1,1,2)==0);

    QVulkanInstance instance;
    instance.setApiVersion(QVersionNumber(1,1));
    instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    assert(instance.create());
    QRhiVulkanInitParams init;
    init.inst = &instance;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::Vulkan, &init));
    assert(rhi);
    const auto *native = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    auto *physical = native->physDev;
    uint32_t n = 0;
    assert(vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr)==VK_SUCCESS);
    QVector<VkExtensionProperties> available(n);
    assert(vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, available.data())==VK_SUCCESS);
    Device device;
    if (device.create(physical, QRhiVulkanInitParams::preferredExtensionsForImportedDevice(),
                      available, VK_API_VERSION_1_1)) {
        rhi.reset();
        QRhiVulkanNativeHandles handles;
        handles.physDev = physical;
        handles.dev = device.device;
        handles.gfxQueueFamilyIdx = device.family;
        rhi.reset(QRhi::create(QRhi::Vulkan, &init, {}, &handles));
        assert(rhi);
        native = static_cast<const QRhiVulkanNativeHandles *>(rhi->nativeHandles());
    }

    for (int generation=1; generation<=2; ++generation) {
        Outputs outputs;
        Target dst[2];
        std::shared_ptr<Job> jobs[2];
        const QSize pixels(64,32);
        for (unsigned i=0;i<2;++i) {
            auto &worker = outputs.workers.emplace_back(std::make_unique<Worker>());
            assert(worker->start(QString::number(i), &instance, *native, queueFor(i,device.count,2)));
            assert(dst[i].create(rhi.get(), pixels));
            auto job = jobs[i] = std::make_shared<Job>();
            job->frame.storage_id = i+1;
            job->frame.generation = generation;
            job->frame.image = VkImage(quintptr(dst[i].texture->nativeTexture().object));
            job->frame.extent = {64,32};
            job->frame.format = VK_FORMAT_R8G8B8A8_UNORM;
            job->upright = i ? pixels.transposed() : pixels;
            if (i) job->views.append(QVariantMap{{"source",QRect(QPoint(),job->upright)},
                {"target",QRect(QPoint(),pixels)},{"rotation",90}});
        }
        assert((outputs.workers[0]->queue()!=outputs.workers[1]->queue())==(device.count>1));
        auto paint = [&](int i, QColor color) {
            auto &job = *jobs[i];
            auto *src = outputs.scene(rhi.get(), job.frame.storage_id, job.upright);
            assert(src);
            QRhiCommandBuffer *cb{};
            assert(rhi->beginOffscreenFrame(&cb)==QRhi::FrameOpSuccess);
            cb->beginPass(src->target.get(), color, {1.f,0});
            cb->endPass();
            std::lock_guard lock(queueLock(0));
            assert(rhi->endOffscreenFrame()==QRhi::FrameOpSuccess);
            job.scene = src->texture->nativeTexture();
        };
        auto check = [&](int i, QColor color) {
            auto &job = *jobs[i];
            assert(job.error.isEmpty() && job.layout!=VK_IMAGE_LAYOUT_UNDEFINED);
            // Test only: substitute GPU completion for QPA's release fence.
            assert(vkQueueWaitIdle(outputs.workers[i]->queue())==VK_SUCCESS);
            dst[i].texture->setNativeLayout(job.layout);
            QRhiCommandBuffer *cb{};
            assert(rhi->beginOffscreenFrame(&cb)==QRhi::FrameOpSuccess);
            QRhiReadbackResult result;
            auto *batch = rhi->nextResourceUpdateBatch();
            batch->readBackTexture(QRhiReadbackDescription(dst[i].texture.get()),&result);
            cb->resourceUpdate(batch);
            assert(rhi->endOffscreenFrame()==QRhi::FrameOpSuccess);
            assert(result.pixelSize==pixels);
            const QImage image(reinterpret_cast<const uchar *>(result.data.constData()),64,32,QImage::Format_RGBA8888);
            assert(image.pixelColor(0,0)==color && image.pixelColor(63,31)==color);
            job.frame.initial_layout = VkImageLayout(dst[i].texture->nativeTexture().layout);
        };

        QSemaphore started, unblock, finished, fast;
        QThread *slowThread = nullptr, *fastThread = nullptr;
        paint(0, Qt::red);
        outputs.workers[0]->submit(jobs[0], [&] {
            slowThread = QThread::currentThread();
            started.release();
            unblock.acquire();
            finished.release();
        });
        assert(started.tryAcquire(1,4000));
        for (QColor color : {Qt::green,Qt::blue,Qt::yellow}) {
            paint(1,color);
            outputs.workers[1]->submit(jobs[1], [&] {
                fastThread = QThread::currentThread();
                fast.release();
            });
            assert(fast.tryAcquire(1,4000));
            assert(fastThread!=slowThread && fastThread!=app.thread() && slowThread!=app.thread());
            check(1,color);
        }
        unblock.release();
        assert(finished.tryAcquire(1,4000));
        check(0,Qt::red);
        // Both QRhi contexts record concurrently. Alternate the order to catch
        // cross-head image, semaphore and command-buffer reuse.
        for (int frame=0; frame<16; ++frame) {
            const QColor colors[] = {frame%2 ? Qt::red : Qt::cyan, frame%2 ? Qt::blue : Qt::green};
            for (int i : {frame%2,1-frame%2}) {
                paint(i,colors[i]);
                outputs.workers[i]->submit(jobs[i], [&] { finished.release(); });
            }
            assert(finished.tryAcquire(2,4000));
            for (int i : {0,1}) check(i,colors[i]);
        }
        // Unplug while both outputs still have jobs. As in the renderer,
        // drain the producer first, then retire consumers before their inputs.
        for (int i : {0,1}) {
            paint(i, Qt::yellow);
            outputs.workers[i]->submit(jobs[i], [&] { finished.release(); });
        }
        {
            std::lock_guard lock(queueLock(0));
            assert(rhi->finish()==QRhi::FrameOpSuccess);
        }
        outputs.drain();
        assert(finished.tryAcquire(2) && jobs[0]->error.isEmpty() && jobs[1]->error.isEmpty());
    }
    qInfo("Vulkan workers passed: 2 threads, %u available graphics queue(s), blocked peer, concurrent frames, in-flight drain and reconnect",device.count);
    rhi.reset();
    device.destroy();
}
