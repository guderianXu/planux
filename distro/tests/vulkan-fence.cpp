// Keep the real allocator, timers, fence queries and Vulkan wait. Substitute
// only the scanout pool, ownership submissions and the DRM handoff.
#ifdef TEST_before
#include PLAOS_FENCE_BASELINE
#else
#include "vulkan_output_platform.cpp"
#endif
#include <QCoreApplication>
#include <QEventLoop>
#include <QScopeGuard>
#include <atomic>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); std::exit(1); \
} } while (0)

bool PlaosLinuxIntegration::queueVulkanFramebuffer(uint32_t, uint64_t, QString *) { std::abort(); }
bool PlaosLinuxIntegration::restoreSafeFramebufferAndWait(QString *) { std::abort(); }
void DrmOutput::unshareFrame(uint32_t, bool) { std::abort(); }

static std::atomic<int> waits{0};
static VkResult injected = VK_SUCCESS;
extern "C" {
decltype(vkWaitForFences) __real_vkWaitForFences;
VkResult __wrap_vkWaitForFences(VkDevice device, uint32_t count, const VkFence *fences,
                                VkBool32 all, uint64_t timeout)
{
    CHECK(QThread::currentThread() != QCoreApplication::instance()->thread());
    ++waits;
    if (injected != VK_SUCCESS) return injected;
    return __real_vkWaitForFences(device, count, fences, all, timeout);
}
}

static void runLoop(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
}

class VulkanPresentationTest {
public:
#ifdef TEST_after
    static void decoderBuffers()
    {
        using namespace VideoDmaBuf;
        Preference pref{false,false,false};
        const auto tiled=I915_FORMAT_MOD_Y_TILED;
        CHECK(!pref.update(tiled,false,true) && !pref.wasOffered);
        CHECK(pref.update(tiled,true,true) && pref.scanout && pref.offered);
        CHECK(!pref.update(tiled,true,true));
        CHECK(pref.update(tiled,false,true) && !pref.scanout && !pref.offered && pref.wasOffered);
        CHECK(pref.update(tiled,true,false) && !pref.scanout && pref.offered);
        CHECK(!pref.update(DRM_FORMAT_MOD_LINEAR,false,true) && pref.offered);
        std::puts("Modifier feedback plug, repeated mode, unplug and old buffer retention passed");
        for (const auto format : {DRM_FORMAT_NV12,DRM_FORMAT_P010}) {
            const uint32_t pitch = format==DRM_FORMAT_NV12 ? 512u : 768u;
            const int fd = memfd_create("video-plane",MFD_CLOEXEC);
            const int alias = dup(fd), second = memfd_create("video-uv",MFD_CLOEXEC);
            CHECK(fd>=0 && alias>=0 && second>=0);
            CHECK(!ftruncate(fd,pitch*270) && !ftruncate(second,pitch*90));
            PlaosDirectBuffer y{fd,320,180,format,pitch,0,DRM_FORMAT_MOD_LINEAR};
            PlaosChromaPlane uv{alias,pitch,pitch*180,DRM_FORMAT_MOD_LINEAR};
            CHECK(valid(y,uv) && valid(y,{second,pitch,0,0}));
            CHECK(!valid(y,{alias,pitch,pitch*179,0}) && !valid(y,{second,pitch,4,0}));
            CHECK(!valid(y,{second,317,0,0}) && !valid(y,{second,pitch,0,1}));
            y.height=179;
            CHECK(!valid(y,uv));
            y.height=180;
            y.offset=UINT32_MAX-1;
            CHECK(!valid(y,uv));
            y.offset=0;
            for (int scenario=0; scenario<5; ++scenario) {
                const bool shared = scenario==0;
                auto plane = shared ? uv : PlaosChromaPlane{second,pitch,0,0};
                QList<uint32_t> closed;
                int adds=0;
                auto fb = framebuffer(y,&plane,[&](int input,uint32_t *handle) {
                    *handle = input==second ? 12 : 11;
                    return input!=second || scenario!=2;
                },[&](uint32_t handle) { return handle==12 && scenario==3; },
                [&](auto h,auto s,auto o,auto m) {
                    CHECK(h[0]==11 && h[1]==(shared?11:12) && h[2]==0);
                    CHECK(s[0]==pitch && s[1]==pitch && !o[0] && o[1]==plane.offset && !m[0] && !m[1]);
                    ++adds;
                    return scenario==4 ? 0u : 91u;
                },[&](uint32_t h) { CHECK(!closed.contains(h)); closed.append(h); });
                CHECK(fb==(scenario<2 ? 91u : 0u));
                CHECK(adds==(scenario==2 || scenario==3 ? 0 : 1));
                CHECK(closed.contains(11) && closed.contains(12)==(scenario==1 || scenario==4));
            }
            y.modifier=I915_FORMAT_MOD_Y_TILED_GEN12_MC_CCS;
            PlaosVideoLayout layout;
            layout.count=4;
            layout.planes[0]={alias,pitch,pitch*160,y.modifier};
            layout.planes[1]={fd,64,pitch*250,y.modifier};
            layout.planes[2]={alias,64,pitch*260,y.modifier};
            CHECK(validModified(y,layout));
            int imported=0, closed=0;
            CHECK(framebuffer(y,nullptr,[&](int dma,uint32_t *out) {
                ++imported; *out=71; return dma==fd;
            },[](auto){return false;},[&](auto h,auto s,auto o,auto m) {
                for (int p=0;p<4;++p) CHECK(h[p]==71 && m[p]==y.modifier);
                CHECK(s[2]==64 && o[3]==pitch*260);
                return 93u;
            },[&](auto h){CHECK(h==71);++closed;},&layout)==93);
            CHECK(imported==1 && closed==1);
            layout.planes[2].fd=second;
            CHECK(!validModified(y,layout));
            layout.planes[2].fd=alias;
            layout.planes[2].modifier=0;
            CHECK(!validModified(y,layout));
            layout.planes[2].modifier=y.modifier;
            layout.planes[2].offset=pitch*270;
            CHECK(!validModified(y,layout));
            layout.planes[2].offset=pitch*250;
            CHECK(!validModified(y,layout));
            layout.count=5;
            CHECK(!validModified(y,layout));
            close(alias); close(second); close(fd);
        }
        std::puts("NV12/P010 shared, split and four-plane compressed layouts, bounds, partial failures and GEM aliases passed");
    }

    static void overlayProperties()
    {
        using namespace VideoPlane;
        std::vector<Plane> planes(3);
        for (unsigned i=0; i<3; ++i) {
            auto &p = planes[i];
            p.id = 100+i;
            p.rgb = true;
            for (int k=0; k<Count; ++k) p.properties[k] = {uint32_t(10+k),0};
            p.properties[Z].value = i;
            p.properties[Alpha].value = 0xffff;
            p.properties[Rotation].value = DRM_MODE_ROTATE_0;
        }
        planes[0].properties[Type].value = DRM_PLANE_TYPE_PRIMARY;
        planes[0].properties[FB].value = 7;
        planes[0].properties[Crtc].value = 8;
        planes[1].properties[Type].value = DRM_PLANE_TYPE_OVERLAY;
        planes[2].properties[Type].value = DRM_PLANE_TYPE_CURSOR;
        CHECK(!choose(planes,8,6) && !choose(planes,9,7));
        auto binding = choose(planes,8,7);
        CHECK(binding && binding.overlay.id==101);
        for (auto [key,value] : {std::pair{Z,0}, {Z,2}, {FB,9}, {Crtc,5}, {Alpha,10}, {Rotation,2}}) {
            auto bad = planes;
            bad[1].properties[key].value = value;
            CHECK(!choose(bad,8,7));
        }
        planes[1].rgb = false;
        CHECK(!choose(planes,8,7));
        binding.rect = QRect(12,15,320,180);
        QHash<uint32_t,uint64_t> values;
        auto store = [&](uint32_t plane, uint32_t key, uint64_t value) {
            values.insert(plane*100+key,value);
            return true;
        };
        CHECK(populate(binding,8,9,0,store));
        CHECK(values.size()==10 && values[10110+X]==12 && values[10110+Y]==15);
        CHECK(values[10110+SrcW]==(320u<<16) && values[10110+SrcH]==(180u<<16));
        values.clear();
        CHECK(populate(binding,8,0,20,store));
        CHECK(values.size()==3 && !values[10110+FB] && !values[10110+Crtc] && values[10010+FB]==20);
        CHECK(!populate(binding,8,9,20,store));
        CHECK(!populate(binding,8,9,0,[](auto...) { return false; }));
        auto &plane = planes[1];
        plane.nv12=true;
        CHECK(!choose(planes,8,7,DRM_FORMAT_NV12));
        plane.bt709=plane.limited=true;
        plane.encoding={45,7};
        plane.range={46,5};
        CHECK(!choose(planes,8,7,DRM_FORMAT_P010));
        plane.p010=true;
        for (auto format : {DRM_FORMAT_NV12,DRM_FORMAT_P010}) {
            auto b=choose(planes,8,7,format);
            CHECK(b && b.format==format);
            b.rect=QRect(10,12,320,180);
            values.clear();
            CHECK(populate(b,8,9,0,store));
            CHECK(values.size()==12 && values[10145]==7 && values[10146]==5);
        }
        std::puts("overlay plane selection, z-order, coordinates and atomic retirement passed");
    }

    static void directScanout(VkDevice device, VkQueue queue)
    {
        int released = 0, imported = 0, removed = 0, queued = 0, completed = 0;
        VulkanOutputAllocator output(nullptr);
        output.m_device = device;
        output.m_queue = queue;
        output.m_configured = true;
        auto &slot = output.m_frames.emplace_back();
        slot.fb = 1;
        slot.publicFrame.extent = {640, 480};
        slot.publicFrame.external_layout = VK_IMAGE_LAYOUT_GENERAL;
        auto &ops = output.m_deviceOperations;
        ops.ownershipBarrier = [](VkDevice, VkQueue, auto...) { return true; };
        ops.removeFramebuffer = [&](int, uint32_t fb) { CHECK(fb == 42); ++removed; return 0; };
        ops.queueFramebuffer = [&](uint32_t fb, uint64_t, QString *) {
            CHECK(fb == 1); ++queued; return true;
        };
        PlaosVulkanOutputCallbacks callbacks{};
        callbacks.opaque = &completed;
        callbacks.frame_presented = [](void *p, uint64_t, uint64_t, const PlaosVulkanPresentationTiming *) {
            ++*static_cast<int *>(p);
        };
        output.callbacks(callbacks);
        char error[256]{};
        PlaosVulkanOutputFrame frame{};
        PlaosDirectBuffer b{3, 640, 480, DRM_FORMAT_XRGB8888, 2560, 0, DRM_FORMAT_MOD_LINEAR,
                            &released, [](void *p) { ++*static_cast<int *>(p); }};
        auto attempt = [&](bool accept) {
            return output.submitDirect(frame.token, frame.generation, b,
                [&](const auto &) { ++imported; return 42u; },
                [&](uint32_t fb, uint64_t token) { CHECK(fb == 42 && token == frame.token); return accept; });
        };
        CHECK(output.acquire(&frame, error, sizeof(error)));
        ++frame.generation;
        CHECK(!attempt(true));
        --frame.generation;
        b.width = 641;
        CHECK(!attempt(true));
        b.width = 640;
        b.fourcc = DRM_FORMAT_ARGB8888;
        CHECK(!attempt(true));
        b.fourcc = DRM_FORMAT_XRGB8888;
        CHECK(!imported && slot.acquired);
        CHECK(attempt(true) && !attempt(true) && !completed && !queued);
        const auto direct = frame.token;
        CHECK(!output.dropUnqueuedFrame(direct, frame.generation));
        output.completedExternalFrame(direct + 1, {});
        CHECK(!completed && output.pendingToken() == direct);
        output.completedExternalFrame(direct, {});
        CHECK(completed == 1 && !released && !removed && !slot.front && !output.gpuFrames());
        CHECK(output.acquire(&frame, error, sizeof(error)));
        CHECK(!attempt(false) && removed == 1 && !released && slot.acquired);
        CHECK(output.present(&frame, VK_NULL_HANDLE, error, sizeof(error)));
        runLoop(20);
        CHECK(queued == 1 && !released);
        output.completedExternalFrame(direct, {});
        CHECK(!released && completed == 1);
        output.completedExternalFrame(frame.token, {});
        CHECK(released == 1 && removed == 2 && completed == 2 && slot.front && output.gpuFrames() == 1);
        std::puts("direct scanout token, generation, format, flip retirement and same-frame Vulkan fallback passed");
    }

    static void mixedScanout(VkDevice device, VkQueue queue)
    {
        for (unsigned game : {0u, 1u}) {
            int released = 0, removed = 0, queued[2]{};
            VulkanOutputAllocator root(nullptr);
            root.m_localCount = 2;
            root.m_others.push_back(std::make_unique<VulkanOutputAllocator>(nullptr));
            for (unsigned i : {0u, 1u}) {
                auto *a = root.at(i);
                a->m_slot = i + 1;
                a->m_configured = true;
                a->m_device = device;
                a->m_queue = queue;
                for (unsigned fb : {1u, 2u}) {
                    auto &slot = a->m_frames.emplace_back();
                    slot.fb = fb;
                    slot.publicFrame.extent = {640,480};
                    slot.publicFrame.external_layout = VK_IMAGE_LAYOUT_GENERAL;
                }
                auto &ops = a->m_deviceOperations;
                ops.ownershipBarrier = [](VkDevice, VkQueue, auto...) { return true; };
                ops.removeFramebuffer = [&](int, uint32_t fb) { CHECK(fb==42); ++removed; return 0; };
                ops.queueFramebuffer = [&,i](uint32_t fb, uint64_t id, QString *) {
                    CHECK(root.owner(id)==root.at(i) && fb<=2);
                    ++queued[i];
                    return true;
                };
            }
            auto *direct = root.at(game);
            auto *desktop = root.at(1-game);
            char error[256]{};
            PlaosVulkanOutputFrame frame{};
            PlaosDirectBuffer b{3,640,480,DRM_FORMAT_XRGB8888,2560,0,DRM_FORMAT_MOD_LINEAR,
                                &released, [](void *p) { ++*static_cast<int *>(p); }};
            CHECK(direct->acquire(&frame, error, sizeof(error)));
            auto attempt = [&](VulkanOutputAllocator *a, bool accept) {
                return a->submitDirect(frame.token, frame.generation, b,
                    [](const auto &) { return 42u; },
                    [&](uint32_t fb, uint64_t id) { CHECK(fb==42 && id==frame.token); return accept; });
            };
            CHECK(!attempt(desktop,true) && attempt(root.owner(frame.token),true));
            const auto first = frame.token;
            for (int n=1; n<=3; ++n) {
                PlaosVulkanOutputFrame other{};
                CHECK(desktop->acquire(&other,error,sizeof(error)));
                CHECK(desktop->present(&other,VK_NULL_HANDLE,error,sizeof(error)));
                runLoop(20);
                CHECK(queued[1-game]==n && queued[game]==0);
                direct->completedExternalFrame(other.token,{});
                desktop->completedExternalFrame(other.token,{});
                CHECK(!released && !removed && !direct->gpuFrames());
                if (n==2) {
                    CHECK(direct->pendingToken()==first);
                    direct->completedExternalFrame(first,{});
                }
            }
            CHECK(desktop->externalPresentedFrames()==3 && direct->externalPresentedFrames()==1);
            if (game==0) {
                int drops = 0, removals = 0;
                desktop->m_deviceOperations.removeFramebuffer = [&](int, uint32_t fb) {
                    CHECK(fb>=60 && fb<=63); ++removals; return 0;
                };
                const auto *base = desktop->m_previousFront;
                CHECK(base && base->front);
                PlaosDirectBuffer video{4,320,180,DRM_FORMAT_XRGB8888,1280,0,DRM_FORMAT_MOD_LINEAR,
                                        &drops, [](void *p) { ++*static_cast<int *>(p); }};
                int yuvFd = memfd_create("mixed-scanout",MFD_CLOEXEC);
                CHECK(yuvFd>=0 && !ftruncate(yuvFd,640*270));
                PlaosChromaPlane uv{yuvFd,640,640*180,0};
                for (unsigned n=0; n<4; ++n) {
                    if (n) {
                        video.fd=yuvFd;
                        video.stride=640;
                        video.fourcc=n==1 ? DRM_FORMAT_NV12 : DRM_FORMAT_P010;
                    }
                    PlaosVulkanOutputFrame f{};
                    CHECK(desktop->acquire(&f,error,sizeof(error)));
                    CHECK(desktop->find(f.token)!=base);
                    auto submit = [&](QRect rect) {
                        return desktop->submitDirect(f.token,f.generation,video,
                            [&](const auto &) { return 60+n; },
                            [&](uint32_t id, uint64_t t) { CHECK(id==60+n && t==f.token); return n<3; },
                            rect,n ? &uv : nullptr);
                    };
                    CHECK(!submit({321,0,320,180}) && !submit({0,0,319,180}));
                    CHECK(submit({100,100,320,180})==(n<3));
                    CHECK(!released && !removed && !direct->gpuFrames());
                    if (n<3) {
                        CHECK(!desktop->dropUnqueuedFrame(f.token,f.generation));
                        desktop->completedExternalFrame(first,{});
                        CHECK(desktop->pendingToken()==f.token);
                        desktop->completedExternalFrame(f.token,{});
                        CHECK(desktop->m_previousFront==base && base->front && desktop->gpuFrames()==3);
                        CHECK(drops==int(n) && removals==int(n));
                    } else {
                        CHECK(drops==2 && removals==3 && base->front);
                        CHECK(desktop->present(&f,VK_NULL_HANDLE,error,sizeof(error)));
                        runLoop(20);
                        CHECK(base->front && drops==2);
                        desktop->completedExternalFrame(f.token,{});
                        CHECK(!base->front && drops==3 && removals==4 && desktop->gpuFrames()==4);
                    }
                }
                close(yuvFd);
                std::puts("primary direct + secondary RGB/NV12/P010 overlay: retained base, stale flips, leases and fallback passed");
            }
            CHECK(direct->acquire(&frame,error,sizeof(error)) && !attempt(direct,false));
            CHECK(removed==1 && !released);
            CHECK(direct->present(&frame,VK_NULL_HANDLE,error,sizeof(error)));
            runLoop(20);
            direct->completedExternalFrame(first,{});
            CHECK(queued[game]==1 && !released);
            direct->completedExternalFrame(frame.token,{});
            CHECK(released==1 && removed==2 && direct->gpuFrames()==1);
        }
        std::puts("mixed direct and Vulkan outputs passed on both heads, including fallback and stale flips");
    }

    static void independentOutputs(VkDevice device, VkQueue queue)
    {
        VulkanOutputAllocator root(nullptr);
        root.m_others.push_back(std::make_unique<VulkanOutputAllocator>(nullptr));
        auto *peer = root.at(1);
        int queued[2]{};
        // Only the mocked ownership operation sees the second queue handle.
        const VkQueue queues[] = {queue, reinterpret_cast<VkQueue>(&queued[1])};
        static VkQueue barrierQueue;
        for (unsigned i = 0; i < 2; ++i) {
            auto *a = root.at(i);
            a->m_slot = i + 1;
            a->m_configured = true;
            a->m_device = device;
            a->m_queue = queue;
            CHECK(root.bindQueue(i, queues[i]));
            for (unsigned fb : {1u, 2u}) {
                auto &storage = a->m_frames.emplace_back();
                storage.fb = fb; // FB IDs may coincide on different cards.
                storage.publicFrame.external_layout = VK_IMAGE_LAYOUT_GENERAL;
            }
            a->m_deviceOperations.ownershipBarrier = [](VkDevice, VkQueue bound, auto...) {
                barrierQueue = bound;
                return true;
            };
            a->m_deviceOperations.queueFramebuffer = [&, i](uint32_t, uint64_t token, QString *) {
                CHECK(root.owner(token) == root.at(i));
                if (++queued[i] == 3) {
                    root.paused(false); // Retire the peer inside its own KMS handoff.
                    root.resumed();
                    return false;
                }
                return true;
            };
        }
        char error[256]{};
        auto submit = [&](VulkanOutputAllocator *a) {
            PlaosVulkanOutputFrame frame{};
            barrierQueue = VK_NULL_HANDLE;
            CHECK(a->acquire(&frame, error, sizeof(error)));
            CHECK(a->present(&frame, VK_NULL_HANDLE, error, sizeof(error)));
            CHECK(barrierQueue == queues[a->m_slot-1]);
            return frame.token;
        };
        CHECK(!root.bindQueue(2, queue) && !root.bindQueue(0, VK_NULL_HANDLE));
        const auto slow = submit(&root);
        const auto fast = submit(peer);
        CHECK(!root.bindQueue(1, queue));
        CHECK(slow != fast && root.owner(slow) == &root && root.owner(fast) == peer);
        runLoop(20);
        CHECK(queued[0] == 1 && queued[1] == 1);
        peer->completedExternalFrame(fast, {});
        const auto second = submit(peer);
        runLoop(20);
        peer->completedExternalFrame(fast, {});
        CHECK(peer->pendingToken() == second && root.pendingToken() == slow);
        peer->completedExternalFrame(second, {});
        CHECK(peer->externalPresentedFrames() == 2 && !root.externalPresentedFrames());
        const auto retired = submit(peer);
        runLoop(20);
        CHECK(queued[1] == 3 && !root.owner(retired) && !root.pendingToken());
        CHECK(root.m_sequences[1] == 3);
        root.completedExternalFrame(slow, {});
        CHECK(!root.externalPresentedFrames());
        std::puts("independent queue binding, ownership, stale events and peer removal passed");
    }
#endif
    enum Case { Ready, Delayed, Drop, Pause, Reconfigure, Timeout, DeviceLost, Stalled };
    static void run(VkDevice device, VkQueue queue, Case test)
    {
        int polls = 0, ticks = 0, queued = 0, available = 0;
        waits = 0;
        injected = test == Timeout ? VK_TIMEOUT : test == DeviceLost ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
        // Submit the fence first, then hold GPU work on a host-signaled timeline.
        // The GUI must never submit or reset a fence being waited on by the worker.
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        ci.pNext = &type;
        VkSemaphore gate{};
        CHECK(vkCreateSemaphore(device, &ci, nullptr, &gate) == VK_SUCCESS);
        auto cleanup = qScopeGuard([&] { vkDestroySemaphore(device, gate, nullptr); });
        VulkanOutputAllocator output(nullptr);
        output.m_device = device;
        output.m_queue = queue;
        output.m_configured = true;
        auto &storage = output.m_frames.emplace_back();
        storage.fb = 1;
        storage.publicFrame.external_layout = VK_IMAGE_LAYOUT_GENERAL;
        PlaosVulkanOutputCallbacks callbacks{};
        callbacks.opaque = &available;
        callbacks.frame_available = [](void *p) { ++*static_cast<int *>(p); };
        output.callbacks(callbacks);
        QObject::connect(&output.m_completionTimer, &QTimer::timeout, [&] { ++ticks; });
        auto &ops = output.m_deviceOperations;
        ops.ownershipBarrier = [](VkDevice d, VkQueue, VkCommandPool, uint32_t, VkImage,
                                  VkImageLayout, VkImageLayout, bool acquire,
                                  VulkanOwnershipSubmission *s, QString *) {
            if (acquire) return true;
            VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            if (vkCreateFence(d, &info, nullptr, &s->fence) != VK_SUCCESS) return false;
            s->inFlight = true;
            return true;
        };
        ops.pollOwnership = [&](VkDevice d, const VulkanOwnershipSubmission &s) {
            if (s.inFlight) ++polls;
            return pollVulkanImageOwnershipBarrier(d, s);
        };
        PlaosVulkanOutputFrame frame{};
        ops.queueFramebuffer = [&](uint32_t fb, uint64_t token, QString *) {
            CHECK(QThread::currentThread() == QCoreApplication::instance()->thread());
            CHECK(fb == 1 && token == frame.token && !queued);
            CHECK(vkGetFenceStatus(device, storage.ownership.fence) == VK_SUCCESS);
            ++queued;
            if (test == Reconfigure) {
                // The native platform rebuilds a pool before a rejected KMS
                // submission returns. Its old token must never complete.
                output.paused(false);
                output.resumed();
                return false;
            }
            return true;
        };
        char error[256]{};
        CHECK(output.acquire(&frame, error, sizeof(error)));
        CHECK(output.present(&frame, VK_NULL_HANDLE, error, sizeof(error)));
        CHECK(!queued);
        const uint64_t value = 1;
        VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        timeline.waitSemaphoreValueCount = 1;
        timeline.pWaitSemaphoreValues = &value;
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.pNext = &timeline;
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &gate;
        submit.pWaitDstStageMask = &stage;
        CHECK(vkQueueSubmit(queue, 1, &submit, storage.ownership.fence) == VK_SUCCESS);
        const auto signal = [&] {
            VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
            info.semaphore = gate;
            info.value = value;
            CHECK(vkSignalSemaphore(device, &info) == VK_SUCCESS);
            CHECK(vkQueueWaitIdle(queue) == VK_SUCCESS); // Test producer only.
        };
        if (test == Ready) {
            signal();
        } else if (test == Timeout || test == DeviceLost || test == Stalled) {
            runLoop(test == Stalled ? 2200 : 100);
            CHECK(output.m_failed && !queued && !output.m_completionTimer.isActive());
            CHECK(waits == 1);
            signal();
            runLoop(20);
            CHECK(!queued);
            return;
        } else {
            runLoop(40);
            CHECK(!queued && !output.m_failed);
            if (test == Drop) {
                CHECK(output.dropUnqueuedFrame(frame.token, frame.generation));
                PlaosVulkanOutputFrame other{};
                CHECK(!output.acquire(&other, error, sizeof(error)));
            }
            signal();
            if (test == Pause) {
                output.paused(false); // Drain before a queued completion can run.
                runLoop(30);
                CHECK(output.m_paused && !queued && !output.m_completionTimer.isActive());
                return;
            }
        }
        runLoop(80);
        CHECK(!output.m_failed && !output.m_completionTimer.isActive());
        if (test == Reconfigure) {
            CHECK(queued == 1 && !output.m_paused && output.m_generation != frame.generation);
            CHECK(!output.pendingToken() && !output.m_kmsQueuedToken);
            output.completedExternalFrame(frame.token, {});
            CHECK(!output.externalPresentedFrames() && !available);
            return;
        }
        if (test == Drop) {
            CHECK(!queued && available == 1 && !output.pendingToken());
            CHECK(output.acquire(&frame, error, sizeof(error)));
            output.cancel(frame.token);
            return;
        }
        CHECK(queued == 1 && output.pendingToken() == frame.token);
        CHECK(output.externalPresentedFrames() == 0);
        output.completedExternalFrame(frame.token, {});
        CHECK(output.externalPresentedFrames() == 1 && available == 1);
        std::printf("%s timer_ticks=%d fence_queries=%d worker_waits=%d kms_queues=%d\n",
                    test == Ready ? "ready" : "delayed_40ms", ticks, polls, waits.load(), queued);
#ifdef TEST_after
        CHECK(ticks == 1 && waits == (test == Ready ? 0 : 1));
        CHECK(polls == (test == Ready ? 1 : 2));
#endif
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    CHECK(qstrcmp(qVersion(), "6.12.0") == 0);
    VkApplicationInfo api{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    api.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &api;
    VkInstance instance{};
    CHECK(vkCreateInstance(&ci, nullptr, &instance) == VK_SUCCESS);
    uint32_t count = 0;
    CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count);
    std::vector<VkPhysicalDevice> devices(count);
    CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS);
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(devices.front(), &props);
    std::printf("%s Qt=%s Vulkan=%s\n", argv[0], qVersion(), props.deviceName);
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    float priority = 1.0f;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceTimelineSemaphoreFeatures features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    features.timelineSemaphore = VK_TRUE;
    di.pNext = &features;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    VkDevice device{};
    CHECK(vkCreateDevice(devices.front(), &di, nullptr, &device) == VK_SUCCESS);
    VkQueue queue{};
    vkGetDeviceQueue(device, 0, 0, &queue);
    using Test = VulkanPresentationTest;
    for (auto test : {Test::Ready, Test::Delayed, Test::Drop, Test::Pause})
        Test::run(device, queue, test);
#ifdef TEST_after
    Test::decoderBuffers();
    Test::overlayProperties();
    Test::directScanout(device, queue);
    Test::mixedScanout(device, queue);
    Test::independentOutputs(device, queue);
    Test::run(device, queue, Test::Reconfigure);
    Test::run(device, queue, Test::Timeout);
    Test::run(device, queue, Test::DeviceLost);
    Test::run(device, queue, Test::Stalled);
    std::puts("drop pause reconfigure timeout device_lost stalled_fence passed");
#endif
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
}
