// Real Qt scene sync and Vulkan readback, with injected KMS results.
// No DRM master, client GPU, or system image is required.
#include "direct_scanout.h"
#include "client_material.h"
#include <QtQuick/private/qsgplaintexture_p.h>
#include "../native-session/direct_frames.h"
#include <QQuickRenderControl>
#include <QScopedValueRollback>
#include <QQuickRenderTarget>
#include <QSGSimpleRectNode>
#include <QVulkanInstance>
#include <rhi/qrhi.h>
#include <cstdio>
#include <cstdlib>
#include <memory>

#define VERIFY(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "direct scanout line %d failed: %s\n", __LINE__, #expr); std::exit(1); \
} } while (0)

static void testLeases()
{
    DirectFrames frames;
    int released[4]{};
    QList<uint32_t> removed;
    auto remove = [&](uint32_t fb) { removed.append(fb); };
    auto submit = [&](int n, bool imported, bool accepted) {
        MacosDirectBuffer b;
        b.fd = n;
        b.lease = &released[n];
        b.release = [](void *value) { ++*static_cast<int *>(value); };
        return frames.submit(n + 1, b,
            [&](const auto &) { return imported ? 100u + n : 0u; },
            [&](uint32_t fb, uint64_t token) {
                VERIFY(fb == 100u + n && token == unsigned(n + 1));
                return accepted;
            }, remove);
    };
    VERIFY(!submit(0, false, true) && removed.isEmpty() && !released[0]);
    VERIFY(!submit(0, true, false) && removed.takeFirst() == 100 && !released[0]);
    VERIFY(submit(0, true, true));
    VERIFY(!submit(1, true, true));
    frames.presented(99, remove);
    VERIFY(frames.queued(1) && removed.isEmpty());
    frames.presented(1, remove);
    VERIFY(!released[0] && !frames.queued(1));
    VERIFY(submit(1, true, true));
    frames.presented(1, remove); // stale completion with a different flip pending
    VERIFY(frames.queued(2) && !released[0]);
    frames.presented(2, remove);
    VERIFY(released[0] == 1 && removed.takeFirst() == 100 && !released[1]);
    frames.presented(3, remove); // normal Vulkan flip replaces direct front
    VERIFY(released[1] == 1 && removed.takeFirst() == 101);
    VERIFY(submit(2, true, true));
    frames.presented(3, remove);
    VERIFY(submit(3, true, true));
    frames.reset(remove); // pause with a pending flip after safe restore
    frames.reset(remove);
    VERIFY(released[2] == 1 && released[3] == 1 && removed.size() == 2);
}

class TestItem final : public QQuickItem {
public:
    TestItem(QQuickItem *parent, QColor value) : QQuickItem(parent), color(value) {
        setFlag(ItemHasContents);
        setSize({64, 48});
    }
    bool offer = false;
private:
    QColor color;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        auto *p = DirectScanout::current;
        if (offer && p) p->replaced = quintptr(old);
        delete old;
        if (offer && p) {
            p->item = this;
            p->marker = new DirectScanout::Marker;
            return p->marker;
        }
        return new QSGSimpleRectNode(boundingRect(), color);
    }
};

// Exercise the packaged material with real R8/RG8 and R16/RG16 samplers.
class VideoItem final : public QQuickItem {
    struct Quad final : QSGGeometryNode {
        QSGGeometry vertices{QSGGeometry::defaultAttributes_TexturedPoint2D(),4};
        GpuSurfaceMaterial material;
    };
public:
    explicit VideoItem(QQuickItem *parent) : QQuickItem(parent) {
        setFlag(ItemHasContents);
        setSize({64,48});
        setZ(10);
    }
    std::shared_ptr<QSGPlainTexture> y, uv;
    bool tenBit = false;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override {
        delete old;
        auto *n = new Quad;
        n->vertices.setDrawingMode(QSGGeometry::DrawTriangleStrip);
        QSGGeometry::updateTexturedRectGeometry(&n->vertices,boundingRect(),{0,0,1,1});
        n->material.texture = y;
        n->material.chroma = uv.get();
        n->material.alpha = false;
        n->material.tenBit = tenBit;
        n->setMaterial(&n->material);
        n->setGeometry(&n->vertices);
        return n;
    }
};

void testDirectScanout(QVulkanInstance &instance)
{
    testLeases();
    QQuickRenderControl control;
    QQuickWindow window(&control);
    window.setVulkanInstance(&instance);
    window.setGeometry(0, 0, 64, 48);
    auto *content = window.contentItem();
    content->setSize(window.size());
    content->setClip(true);
    VERIFY(control.initialize());
    auto *rhi = control.rhi();
    std::unique_ptr<QRhiTexture> texture(rhi->newTexture(QRhiTexture::RGBA8, window.size(), 1,
        QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    VERIFY(texture->create());
    std::unique_ptr<QRhiRenderBuffer> depth(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, window.size()));
    VERIFY(depth->create());
    std::unique_ptr<QRhiTextureRenderTarget> target(rhi->newTextureRenderTarget(
        QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()), depth.get())));
    std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
    target->setRenderPassDescriptor(pass.get());
    VERIFY(target->create());
    TestItem background(content, Qt::black);
    QQuickItem group(content);
    group.setSize(window.size());
    TestItem app(&group, Qt::green), overlay(content, Qt::red);
    app.offer = true;
    overlay.setSize({8, 8});
    int skipped = 0, fallback = 0;
    for (int i = 0; i < 12; ++i) {
        overlay.setOpacity(i == 2 ? 1 : 0);
        group.setOpacity(i == 3 ? 0.5 : 1);
        group.setClip(i == 4);
        group.setScale(i == 5 ? 0.75 : 1);
        group.setX(i == 6 ? 1 : 0);
        app.update();
        window.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target.get()));
        control.beginFrame();
        control.polishItems();
        DirectScanout::Probe probe;
        {
            // Frame 9 simulates capture/colour conversion with probes disabled.
            QScopedValueRollback<DirectScanout::Probe *> scope(DirectScanout::current, i == 9 ? nullptr : &probe);
            VERIFY(control.sync());
        }
        const bool ready = DirectScanout::unobstructed(&window, probe.marker);
        VERIFY(ready == (i < 2 || (i >= 7 && i != 9)));
        if (ready && i != 7 && i != 11) {
            ++skipped;
            control.endFrame();
            continue;
        }
        // KMS rejection or an obstruction restores normal content within
        // this frame. The probe node must never reach the Vulkan draw.
        if (probe.item) {
            probe.item->update();
            VERIFY(control.sync());
        }
        ++fallback;
        control.render();
        QRhiReadbackResult read;
        auto *updates = rhi->nextResourceUpdateBatch();
        updates->readBackTexture(QRhiReadbackDescription(texture.get()), &read);
        control.commandBuffer()->resourceUpdate(updates);
        control.endFrame();
        VERIFY(rhi->finish() == QRhi::FrameOpSuccess);
        VERIFY(read.data.size() == 64 * 48 * 4);
        QImage image(reinterpret_cast<const uchar *>(read.data.constData()), 64, 48, QImage::Format_RGBA8888);
        if (i != 3) VERIFY(image.pixelColor(32, 24) == QColor(Qt::green));
        if (i == 2) VERIFY(image.pixelColor(2, 2) == QColor(Qt::red));
    }
    // The other output may have foreground geometry above the fullscreen
    // client. Its first pixel over the seam must cancel direct scanout.
    for (int x : {0,32}) {
        const QRect viewport(x,0,32,48);
        group.setX(x);
        group.setWidth(32);
        app.setWidth(32);
        overlay.setOpacity(1);
        for (int overlap : {0,1}) {
            overlay.setX(x ? 24+overlap : 32-overlap);
            app.update();
            control.beginFrame();
            control.polishItems();
            DirectScanout::Probe probe;
            QScopedValueRollback<DirectScanout::Probe *> scope(DirectScanout::current, &probe);
            VERIFY(control.sync());
            VERIFY(DirectScanout::unobstructed(&window, probe.marker, viewport) == !overlap);
            VERIFY(!DirectScanout::unobstructed(&window, probe.marker, viewport.translated(1,0)));
            control.endFrame();
        }
    }
    {
        // A windowed video on the right output reuses an already drawn
        // desktop. Changing any other node requires a fresh composition.
        DirectScanout::OverlayHistory history;
        group.setPosition({36,8});
        app.setSize({24,26});
        QQuickItem title(&group);
        title.setPosition({0,-8});
        title.setSize({24,8});
        title.setClip(true);
        TestItem chrome(&title,Qt::white);
        chrome.setSize({24,10}); // extends into video, but clipped by the title bar
        overlay.setPosition({38,10});
        overlay.setOpacity(0);
        const QRect video(36,8,24,26);
        for (int n=0; n<9; ++n) {
            if (n==3) background.update();
            if (n==5) overlay.setOpacity(1);
            if (n==6) overlay.setOpacity(0);
            if (n==8) group.setX(37);
            app.update();
            control.beginFrame();
            control.polishItems();
            DirectScanout::Probe probe;
            probe.allowOverlay = true;
            {
                QScopedValueRollback<DirectScanout::Probe *> scope(DirectScanout::current, n ? &probe : nullptr);
                control.sync();
            }
            const bool promote = n && DirectScanout::unobstructed(&window,probe.marker,video)
                && history.unchanged(&window,probe);
            VERIFY(promote == (n==1 || n==2 || n==4 || n==7));
            if (promote) {
                control.endFrame();
                continue;
            }
            if (probe.item) {
                probe.item->update();
                control.sync();
            }
            control.render();
            control.endFrame();
            history.composited(&window);
        }
        std::puts("overlay history passed for video updates, desktop damage, foreground and movement");
    }
    for (bool ten : {false,true}) {
        VideoItem player(content);
        player.tenBit = ten;
        window.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target.get()));
        control.beginFrame();
        auto *batch = rhi->nextResourceUpdateBatch();
        auto make = [&](QRhiTexture::Format format, QSize size, QByteArray bytes) {
            auto *tex = rhi->newTexture(format,size);
            VERIFY(tex->create());
            if (ten) {
                QByteArray expanded;
                for (char value : bytes) {
                    expanded.append(char(0));
                    expanded.append(value); // 8-bit code * 4, then left-aligned
                }
                bytes = expanded;
            }
            QRhiTextureSubresourceUploadDescription sub(bytes);
            sub.setSourceSize(size);
            batch->uploadTexture(tex,QRhiTextureUploadDescription(QRhiTextureUploadEntry(0,0,sub)));
            auto wrap = std::make_shared<QSGPlainTexture>();
            wrap->setTexture(tex);
            wrap->setTextureSize(size);
            wrap->setOwnsTexture(true);
            wrap->setHasAlphaChannel(false);
            wrap->setFiltering(QSGTexture::Nearest);
            return wrap;
        };
        player.y = make(ten ? QRhiTexture::R16 : QRhiTexture::R8,{8,2},
                        QByteArray::fromHex("1010ebeb3f3f20201010ebeb3f3f2020"));
        player.uv = make(ten ? QRhiTexture::RG16 : QRhiTexture::RG8,{4,1},
                         QByteArray::fromHex("8080808066f0f076"));
        control.commandBuffer()->resourceUpdate(batch);
        control.polishItems();
        control.sync();
        control.render();
        QRhiReadbackResult read;
        batch = rhi->nextResourceUpdateBatch();
        batch->readBackTexture(QRhiReadbackDescription(texture.get()),&read);
        control.commandBuffer()->resourceUpdate(batch);
        control.endFrame();
        VERIFY(rhi->finish()==QRhi::FrameOpSuccess && read.data.size()==64*48*4);
        QImage image(reinterpret_cast<const uchar *>(read.data.constData()),64,48,QImage::Format_RGBA8888);
        int x=8;
        for (QColor expected : {Qt::black,Qt::white,Qt::red,Qt::blue}) {
            const auto actual = image.pixelColor(x,24);
            VERIFY(qAbs(actual.red()-expected.red())<=3 && qAbs(actual.green()-expected.green())<=3
                && qAbs(actual.blue()-expected.blue())<=3 && actual.alpha()==255);
            x+=16;
        }
        std::printf("%s Vulkan fallback BT.709 black/white/red/blue passed\n",ten?"P010":"NV12");
    }
    window.setRenderTarget({});
    target.reset();
    pass.reset();
    texture.reset();
    depth.reset();
    control.invalidate();
    std::printf("direct scanout simulated flips=%d composited=%d lease and fallback tests passed\n", skipped, fallback);
}
