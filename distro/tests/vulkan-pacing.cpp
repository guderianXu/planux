#include "platform_state_timer.h"
#include "linux-desktop/compositor/output_schedule.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <cstdio>
#include <cstdlib>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); std::exit(1); \
} } while (0)

// Only the Qt event plumbing is simulated. The three scheduler methods come
// from the packaged renderer, with the same zero-delay single-shot frame timer.
class CompositorVulkanRenderer final : public QObject
{
    Q_OBJECT
public:
    CompositorVulkanRenderer()
    {
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] {
            ++renderTicks;
            m_frameQueued = false;
            m_dirty = false;
        });
    }
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::MetaCall) ++postedCalls;
        return QObject::event(event);
    }
    void markDirty();
    static void frameAvailableThunk(void *);
    Q_INVOKABLE void requestFrame();
    void available(int count)
    {
        for (int i = 0; i < count; ++i) frameAvailableThunk(this);
        QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    }
    QTimer timer;
    OutputSchedule m_outputs;
    QTimer *m_frameTimer = &timer;
    bool m_nativeOutput = true, m_active = true, m_rendering = false, m_dirty = false;
    bool m_paused = false, m_stopped = false, m_shutdown = false, m_fatal = false;
    bool m_frameQueued = false, m_outputFrameAvailable = false, m_deadlinePacing = false;
    int m_actualFrameCallbackCount = 0, m_pendingNativeToken = 0;
    int renderTicks = 0, postedCalls = 0;
    struct { qint64 delayNs(qint64) const { return 0; } } m_deadline;
    static qint64 monotonicNs() { return 0; }
};
#ifdef TEST_before
#include "baseline.inc"
#else
#include "linux-desktop/compositor/vulkan_frame_scheduling.inc"
#endif
#include "vulkan-pacing.moc"

static void runLoop(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, Qt::PreciseTimer, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    CHECK(argc == 2);
    const bool before = QByteArray(argv[1]) == "before";
    CompositorVulkanRenderer renderer;
    renderer.available(512);
    CHECK(renderer.m_actualFrameCallbackCount == 512);
    CHECK(renderer.postedCalls == (before ? 512 : 0));
    CHECK(!renderer.timer.isActive() && !renderer.m_frameQueued);
    std::printf("%s clean_callbacks=512 posted_calls=%d render_ticks=%d\n",
                argv[1], renderer.postedCalls, renderer.renderTicks);
    renderer.m_pendingNativeToken = 7;
    renderer.markDirty();
    renderer.available(50);
    CHECK(renderer.m_dirty && !renderer.timer.isActive());
    renderer.m_pendingNativeToken = 0;
    renderer.available(50);
    CHECK(renderer.timer.isActive() && renderer.renderTicks == 0);
    for (int i = 0; i < 100; ++i) renderer.markDirty();
    runLoop(30);
    CHECK(renderer.renderTicks == 1 && !renderer.m_dirty);
    renderer.m_paused = true;
    renderer.markDirty();
    renderer.available(2);
    CHECK(!renderer.timer.isActive());
    renderer.m_paused = false;
    renderer.available(2);
    runLoop(30);
    CHECK(renderer.renderTicks == 2 && !renderer.timer.isActive());
    if (before) return 0;

    auto &schedule = renderer.m_outputs;
    schedule.configure({QVariantMap{{"width",1920},{"height",1080},{"pixelWidth",1920},
                                    {"pixelHeight",1080},{"refreshHz",60}},
                        QVariantMap{{"x",1920},{"width",720},{"height",1280},{"pixelWidth",1920},
                                    {"pixelHeight",1080},{"rotation",90},{"refreshHz",144}}});
    CHECK(schedule.heads[1].upright()==QSize(1080,1920));
    CHECK(schedule.canScanOut(0) && !schedule.canScanOut(1));
    schedule.heads[1].logical.translate(-1,0);
    CHECK(!schedule.canScanOut(0));
    schedule.heads[1].logical.translate(1,0);
    CHECK(schedule.next(0,false)==0);
    CHECK(schedule.next(0,false,nullptr,true)==1);
    schedule.heads[1].dirty = false;
    CHECK(schedule.next(0,false,nullptr,true)==-1);
    schedule.invalidate();
    schedule.heads[0].renderingToken = 123;
    schedule.available();
    schedule.invalidate();
    CHECK(schedule.next(0,false)==1);
    schedule.heads[0].renderingToken = 0;
    schedule.begin(0);
    auto &slow = schedule.heads[0];
    slow.token = 11; slow.generation = 3;
    slow.directPending = true;
    for (int n=1; n<=8; ++n) {
        schedule.invalidate();
        CHECK(schedule.next(0,false)==1);
        schedule.begin(1);
        auto &fast = schedule.heads[1];
        fast.token = 90+n; fast.generation = 3;
        CHECK(schedule.next(0,false)==-1);
        CHECK(schedule.complete(90+n,2)==-1 && schedule.complete(90+n,3)==1);
        CHECK(schedule.complete(90+n,3)==-1);
    }
    CHECK(slow.directPending && !slow.directActive && !slow.directPresented);
    CHECK(!schedule.heads[1].directPresented && schedule.heads[1].presented==8);
    CHECK(schedule.complete(11,2)==-1 && slow.directPending);
    CHECK(schedule.complete(11,3)==0 && schedule.next(0,false)==0);
    CHECK(slow.directActive && !slow.directPending && slow.directPresented==1);
    slow.token = 12; slow.generation = 3;
    CHECK(schedule.complete(11,3)==-1 && slow.directActive);
    CHECK(schedule.complete(12,3)==0 && !slow.directActive && slow.directPresented==1);
    auto &video = schedule.heads[1];
    video.token = 120;
    video.generation = 3;
    video.overlayPending = true;
    video.pendingVideoBits = 8;
    video.pendingModified = true;
    CHECK(schedule.complete(120,2)==-1 && !video.overlayActive && video.overlayPending);
    CHECK(video.pendingModified && !video.modifiedVideoPresented);
    CHECK(schedule.complete(120,3)==1 && video.overlayActive && !video.overlayPending);
    CHECK(video.overlayPresented==1 && !video.directPresented && !slow.overlayPresented);
    CHECK(video.nv12Presented==1 && !video.p010Presented && !video.pendingVideoBits);
    CHECK(!video.pendingModified && video.modifiedVideoPresented==1);
    video.token = 121;
    video.generation = 3;
    CHECK(schedule.complete(121,3)==1 && !video.overlayActive && video.overlayPresented==1);
    video.token=122;
    video.generation=3;
    video.overlayPending=true;
    video.pendingVideoBits=10;
    CHECK(schedule.complete(122,3)==1 && video.nv12Presented==1 && video.p010Presented==1);
    CHECK(video.modifiedVideoPresented==1);
    schedule.begin(0);
    CHECK(schedule.next(0,false)==-1);
    schedule.invalidate(QRect(2000,10,50,50));
    CHECK(!slow.dirty && schedule.next(0,false)==1);
    CHECK(slow.deadline.intervalNs() > schedule.heads[1].deadline.intervalNs());
    schedule.invalidate();
    for (auto &head : schedule.heads) {
        head.deadline.observeWork(2000000);
        CHECK(head.deadline.observePresentation(100000000, 100100000));
    }
    qint64 wait = -1;
    CHECK(schedule.next(101000000,true,&wait)==1 && wait>3000000 && wait<4000000);
    schedule.heads[1].blocked = true;
    CHECK(schedule.next(101000000,true,&wait)==0 && wait>12000000);
    schedule.available();
    slow.vrr = true;
    CHECK(schedule.next(101000000,true,&wait)==0 && !wait);
    schedule.configure({});
    std::puts("independent 60/144 Hz deadlines, VRR, pending, stale generation, dirty region and rotation passed");

    PlatformStateTimer updates, heartbeat;
    int writes = 0, ticks = 0, latest = 0, published = -1;
    QObject::connect(&updates, &QTimer::timeout, [&] {
        ++writes;
        published = latest;
        updates.published();
    });
    QObject::connect(&heartbeat, &QTimer::timeout, [&] { ++ticks; });
    updates.configure(true, false);
    heartbeat.configure(true, true);
    runLoop(1100);
    CHECK(ticks > 0 && writes == 0 && !updates.isActive());
    std::printf("idle_ms=1100 periodic_ticks=%d event_driven_ticks=%d\n", ticks, writes);
    heartbeat.configure(false, false);
    for (int i = 1; i <= 512; ++i) {
        latest = i;
        updates.countersChanged();
    }
    CHECK(updates.isActive() && writes == 0);
    runLoop(550);
    CHECK(writes == 1 && published == 512 && !updates.isActive());
    updates.countersChanged();
    updates.published(); // An immediate lifecycle write supersedes the queued one.
    CHECK(!updates.isActive());
    updates.writeFailed();
    CHECK(updates.isActive());
    updates.stop(); // Simulate expiration followed by another failed write.
    updates.writeFailed();
    CHECK(!updates.isActive());
    updates.published();
    updates.countersChanged();
    updates.configure(false, false); // Teardown must cancel the pending write.
    updates.countersChanged();
    CHECK(!updates.isActive());
    updates.configure(false, true);
    CHECK(!updates.isActive());
    std::puts("burst_updates=512 snapshots=1 pause_resume=ok teardown=ok");
}
