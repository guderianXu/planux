// Render the same scene twice on Qt Quick's Vulkan backend, alternating two
// output textures. Compare every pixel against a separate clearing render.
#include "output_damage.h"
#include "output_occlusion.h"
#include <QSGFlatColorMaterial>
#include <QSGTextureMaterial>
#include <QGuiApplication>
#include <QElapsedTimer>
#include <QQuickRenderControl>
#include <QSGSimpleRectNode>
#include <QVulkanInstance>
#include <QVersionNumber>
#include <rhi/qrhi_platform.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); std::exit(1); \
} } while (0)

static const QSize extent(320, 180);
static const QRect screen(QPoint(), extent);

class Client : public QQuickItem
{
public:
    explicit Client(QQuickItem *parent) : QQuickItem(parent)
    {
        setFlag(ItemHasContents);
        setSize({32, 20});
    }
    void change(QColor c) { color = c; update(); }
    QRect hint;
    bool preprocess = false;
private:
    QColor color = Qt::red;
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override
    {
        auto *node = old ? static_cast<QSGSimpleRectNode *>(old) : new QSGSimpleRectNode;
        node->setFlag(QSGNode::UsePreprocess, preprocess);
        const auto pixels = OutputDamage::footprint(hint, size().toSize(), itemTransform(window()->contentItem(), nullptr));
        QScopedValueRollback<OutputDamage::SurfaceUpdate> scope(OutputDamage::updating, {node, pixels});
        node->setRect(boundingRect());
        node->setColor(color);
        return node;
    }
};

class Quad : public QQuickItem
{
public:
    explicit Quad(QQuickItem *parent) : QQuickItem(parent) { setFlag(ItemHasContents); }
    bool rgbx = true;
    bool preprocess = false;
    QRegion hint;
    QColor color = Qt::green;
private:
    struct Node : Occlusion::SurfaceNode {
        QSGGeometry vertices{QSGGeometry::defaultAttributes_Point2D(), 4};
        QSGFlatColorMaterial fill;
        Node() {
            vertices.setDrawingMode(QSGGeometry::DrawTriangleStrip);
            setGeometry(&vertices);
            setMaterial(&fill);
        }
    };
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override
    {
        auto *node = old ? static_cast<Node *>(old) : new Node;
        const auto pixels = OutputDamage::footprint({}, size().toSize(), itemTransform(window()->contentItem(), nullptr));
        QScopedValueRollback<OutputDamage::SurfaceUpdate> scope(OutputDamage::updating, {node, pixels});
        node->setCoverage(boundingRect(), rgbx, hint, smooth());
        node->setFlag(QSGNode::UsePreprocess, preprocess);
        node->fill.setColor(color);
        node->fill.setFlag(QSGMaterial::Blending); // Match GpuSurfaceMaterial for RGBX too.
        QSGGeometry::updateRectGeometry(&node->vertices, boundingRect());
        node->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        return node;
    }
};

// Keep updating the back buffer while hidden. Two adjacent quads can cover it
// together, but even a one-pixel gap or an opaque-region hole must reveal it.
struct Stack {
    QQuickItem group, front;
    Quad back, left, right;
    Stack(QQuickItem *parent, QSize size, bool profile)
        : group(parent), front(&group), back(parent), left(&front), right(&front)
    {
        group.setObjectName("compositorMovingWindow");
        group.setZ(1);
        group.setPosition(profile ? QPointF() : QPointF(18, 25));
        back.setPosition(group.position());
        front.setSize({35, 40});
        back.setSize(profile ? size : QSize(80, 40));
        back.rgbx = false;
        left.setSize(profile ? size : QSize(40, 40));
        right.setSize({40, 40});
        right.setX(40);
        right.setVisible(!profile);
        right.color = Qt::blue;
        if (profile) {
            front.setZ(1);
            for (int i = 0; i < 7; ++i) {
                auto *layer = new Quad(&group);
                layer->rgbx = false;
                layer->color = QColor(23 * i, 128, 214, 150);
                layer->setSize(size);
            }
        }
    }

    int advance(int i, bool profile)
    {
        back.color = QColor(60 + 2 * i, 190 - i, 20, 175);
        back.update();
        if (profile) {
            left.color = QColor(20 + i, 220 - i, 100);
            left.update();
            return 8;
        }
        right.setX(i == 6 ? 41 : 40);
        front.setOpacity(i == 5 ? 0.5 : 1);
        front.setClip(i == 7);
        front.setScale(i == 9 ? 0.95 : 1);
        front.setX(i == 10 ? 0.5 : 0);
        front.setVisible(i != 11);
        back.setZ(i == 12 ? 2 : 0);
        left.rgbx = i < 13;
        left.setSmooth(i == 21 || i == 22);
        left.preprocess = i == 19;
        group.setX(i == 3 ? 19 : i == 20 ? -10 : 18);
        back.setX(i == 20 ? -10 : 18);
        front.setRotation(i == 23 ? 5 : 0);
        left.hint = QRegion(0, 0, 40, 40);
        if (i == 13) left.hint -= QRect(2, 2, 1, 1);
        if (i == 21) left.hint -= QRect(10, 10, 3, 3);
        if (i == 14) left.hint = {};
        left.color = i == 14 ? QColor(0, 255, 0, 120) : QColor(Qt::green);
        if (i >= 13) left.update();
        return i == 3 || (i >= 5 && i <= 7) || (i >= 9 && i <= 14)
            || i == 16 || i == 19 || i == 21 || i == 23 ? 0 : 1;
    }
};

// Use a nonuniform texture so incorrect UVs or bridges between strips
// cannot pass the pixel comparison as they could with flat rectangles.
struct Pattern : QQuickItem {
    QImage image;
    QRect hint;
    bool direct = true;
    explicit Pattern(QQuickItem *parent, QSize size) : QQuickItem(parent),
        image(size, QImage::Format_RGBA8888_Premultiplied)
    {
        setFlag(ItemHasContents);
        setSize(size);
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                image.setPixelColor(x, y, QColor((5*x) & 255, (3*y) & 255, (x+y) & 255, 176));
    }
    struct Node : Occlusion::SurfaceNode {
        QSGGeometry full{QSGGeometry::defaultAttributes_TexturedPoint2D(), 4};
        QSGTextureMaterial material;
        std::unique_ptr<QSGTexture> texture;
        Node() {
            full.setDrawingMode(QSGGeometry::DrawTriangleStrip);
            setGeometry(&full);
            setMaterial(&material);
        }
    };
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override
    {
        auto *node = old ? static_cast<Node *>(old) : new Node;
        const auto pixels = OutputDamage::footprint(hint, image.size(), itemTransform(window()->contentItem(), nullptr));
        QScopedValueRollback<OutputDamage::SurfaceUpdate> scope(OutputDamage::updating, {node, pixels});
        if (!node->texture || !hint.isEmpty()) {
            node->texture.reset(window()->createTextureFromImage(image));
            CHECK(node->texture);
            node->material.setTexture(node->texture.get());
        }
        node->material.setFiltering(smooth() ? QSGTexture::Linear : QSGTexture::Nearest);
        node->directTexture = direct;
        node->setCoverage(boundingRect(), false, {}, smooth());
        QSGGeometry::updateTexturedRectGeometry(&node->full, boundingRect(), QRectF(0, 0, 1, 1));
        node->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        return node;
    }
};

struct Cutout {
    Pattern back;
    Quad cover;
    Cutout(QQuickItem *parent, QSize size, bool profile)
        : back(parent, profile ? size : QSize(160, 96)), cover(parent)
    {
        cover.setZ(1);
        if (profile) {
            cover.setPosition({490, 200});
            cover.setSize({930, 640});
            for (int i = 0; i < 5; ++i) new Pattern(parent, size);
        } else {
            back.setPosition({20, 18});
            cover.setObjectName("compositorMovingWindow");
            cover.setPosition({65, 38});
            cover.setSize({70, 48});
        }
    }
    void advance(int i, bool profile)
    {
        if (profile) {
            // Change the visible front each frame, including on target reuse.
            cover.color = QColor(60 + i, 210 - i, 90);
            cover.update();
            return;
        }
        if (i >= 16) {
            // No new back texture or geometry. Only the moving cover can
            // repair the old location and expose the retained client.
            cover.setX(65 + (i - 15) * 7);
            return;
        }
        back.hint = QRect(20, 10, 110, 70);
        if (i == 3 || i == 4) back.hint = QRect(60, 31, 5, 7);
        if (i == 5 || i == 6) back.hint = QRect(8, 4, 12, 15);
        back.image.setPixelColor(back.hint.center(), QColor(215, i * 7, 240, 206));
        back.direct = i != 12;
        back.setSmooth(i % 2 == 0);
        back.update();
        cover.setOpacity(i == 7 ? 0.5 : 1);
        cover.setVisible(i != 14);
        cover.setX(i == 13 ? 130 : 65);
        cover.rgbx = i != 10 && i != 11;
        cover.setSmooth(false);
        cover.hint = {};
        if (i == 10)
            for (int x = 1; x < 70; x += 3) cover.hint |= QRect(x, 0, 1, 48);
        if (i == 11) cover.hint = QRegion(0, 0, 70, 48) - QRect(12, 7, 1, 1);
        if (i >= 10 && i <= 12) cover.update();
    }
};

struct Output {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiRenderPassDescriptor> pass;
    std::unique_ptr<QRhiTextureRenderTarget> target;
    OutputDamage::RetainedTarget retained;
    void create(QRhi *rhi, QRhiRenderBuffer *depth, QSize pixels)
    {
        texture.reset(rhi->newTexture(QRhiTexture::RGBA8, pixels, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        CHECK(texture->create());
        target.reset(rhi->newTextureRenderTarget(
            QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()), depth)));
        pass.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(pass.get());
        CHECK(target->create());
    }
};

enum class Scene { Client, Drag, ScissorProbe, Occlusion, Cutout };

static QList<QByteArray> render(QVulkanInstance &instance, bool partial, Scene sceneType,
                               bool profile = false)
{
    const bool drag = sceneType == Scene::Drag;
    const bool probe = sceneType == Scene::ScissorProbe;
    const bool occlusion = sceneType == Scene::Occlusion;
    const bool cutout = sceneType == Scene::Cutout;
    const bool damage = (partial && !(profile && occlusion)) || (profile && cutout);
    const QSize extent = profile ? QSize(1920, 1080) : ::extent;
    const QRect screen(QPoint(), extent);
    QQuickRenderControl control;
    QQuickWindow window(&control);
    window.setVulkanInstance(&instance);
    window.setGeometry(screen);
    window.setColor(Qt::transparent);
    auto *content = window.contentItem();
    content->setSize(extent);
    content->setClip(damage);
    CHECK(control.initialize());
    auto *rhi = control.rhi();
    CHECK(rhi && rhi->backend() == QRhi::Vulkan);
    if (partial && !probe) qInfo() << "Qt" << qVersion() << rhi->backendName() << rhi->driverInfo().deviceName;
    QList<QByteArray> frames;
    {
        std::unique_ptr<QRhiRenderBuffer> depth(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, extent));
        CHECK(depth->create());
        Output outputs[2];
        for (auto &out : outputs) out.create(rhi, depth.get(), extent);
        QQuickItem scene(content);
        scene.setObjectName("compositorScene");
        scene.setSize(extent);
        QQuickItem world(&scene);
        world.setObjectName("compositorBackdropWorld");
        world.setSize(extent);
        QQuickRectangle base(&world);
        base.setObjectName("compositorOpaqueBase");
        base.setSize(extent);
        base.setColor(QColor("#111722"));
        QQuickItem frame(&world);
        frame.setObjectName("compositorMovingWindow");
        frame.setVisible(drag);
        frame.setSize(profile ? QSizeF(640, 390) : QSizeF(82, 54));
        QQuickRectangle shadow(&frame);
        shadow.setPosition({-5, -3});
        shadow.setSize(frame.size() + QSizeF(10, 11));
        shadow.setColor(QColor(0, 0, 0, 100));
        QQuickRectangle title(&frame);
        title.setSize({frame.width(), 12});
        title.setColor(Qt::lightGray);
        Client a(drag ? &frame : &world), b(&world);
        if (drag) {
            b.setObjectName("compositorMovingWindow");
            a.setPosition({0, 12});
            a.setSize({frame.width(), frame.height() - 12});
        } else a.setPosition({18, 25});
        b.setPosition({76, 25});
        QQuickRectangle overlay(&scene);
        overlay.setPosition({39, 14});
        overlay.setSize({88, 62});
        overlay.setColor(QColor(220, 155, 88, 120));
        OutputDamage::Tracker tracker;
        std::unique_ptr<Stack> stack;
        if (occlusion) stack = std::make_unique<Stack>(&world, extent, profile);
        std::unique_ptr<Cutout> cut;
        if (cutout) cut = std::make_unique<Cutout>(&world, extent, profile);
        qint64 trimmed = 0, skipped = 0, covered = 0;
        qint64 culled = 0;
        int partialCount = 0;
        qint64 outside = 0;
        const int count = profile ? 69 : (cutout ? 22 : occlusion ? 25 : probe ? 4 : drag ? 18 : 21);
        QList<qint64> times;
        for (int i = 0; i < count; ++i) {
            auto &out = outputs[i % 2];
            int expected = 0;
            if (cutout) {
                cut->advance(i, profile);
                if (profile) {
                    a.setPosition({360, 180});
                    a.setSize({1200, 720});
                    a.change(QColor(30 + i, 120, 220));
                }
            } else if (occlusion) {
                expected = stack->advance(i, profile);
                if (!profile && (i == 18 || i == 19)) {
                    // A separate preprocessed glyph or effect must not disable the stack.
                    b.preprocess = i == 18;
                    b.change(Qt::yellow);
                }
            } else if (drag) {
                frame.setPosition({23. + 6 * i, 36. + 2 * i});
                if (!profile) {
                    if (i == 3) a.change(Qt::yellow);
                    if (i == 4) {
                        b.setPosition({152, 48});
                        b.change(Qt::blue);
                    }
                    if (i == 5) frame.setPosition({-37.5, 15.25});
                    if (i == 6) frame.setPosition({-20, 13});
                    if (i == 7) frame.setPosition({245, 134});
                    if (i == 10) frame.setScale(0.8);
                    if (i == 12) frame.setScale(1);
                    if (i == 15) overlay.setPosition({85, 53});
                }
            } else if (profile) {
                // Each image must change even when reused every second frame.
                a.change(QColor(18 + 3 * i, 210 - i, 60 + 2 * i));
            } else if (probe) {
                // Deliberately change the whole source but advertise a smaller
                // interior. Only this isolated probe should leave old pixels.
                if (i == 3) { a.hint = QRect(5, 5, 5, 5); a.change(Qt::green); }
                else { b.change(i % 2 ? Qt::blue : Qt::yellow); }
            } else {
                if (i == 5) a.setPosition({150, 55});
                if (i == 7) overlay.setOpacity(0.4);
                if (i == 9) b.setVisible(false);
                if (i == 10) b.setVisible(true);
                if (i == 12) base.setOpacity(0.5);
                if (i == 13) base.setOpacity(1);
                if (i == 16) b.preprocess = true;
                if (i == 18) b.preprocess = false;
                (i % 2 ? a : b).change(QColor(25 + i * 8, 190 - i * 5, 67 + i * 3, 150));
            }
            QElapsedTimer clock;
            clock.start();
            window.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(out.target.get()));
            control.beginFrame();
            control.polishItems();
            CHECK(control.sync());
            QRect repair;
            if (damage) {
                const bool eligible = profile || probe || drag || cutout || i != 11;
                bool partialMove = false;
                repair = tracker.prepare(&window, rhi, out.texture.get(), depth.get(), out.retained,
                                         eligible, &partialMove);
                if (occlusion) {
                    // Exposing and re-covering the live window must preserve
                    // the partial repair of both alternating output buffers.
                    if (i == 3 || i == 4) CHECK(partialMove && !repair.isEmpty());
                } else if (cutout && !profile) {
                    if (i >= 17) CHECK(partialMove && repair == QRect(64 + (i - 17) * 7, 37, 86, 50));
                } else CHECK(partialMove == (drag && !repair.isEmpty()));
                if (!repair.isEmpty()) {
                    ++partialCount;
                    outside += screen.width() * screen.height() - repair.width() * repair.height();
                }
                if (profile && i >= 2) CHECK(!repair.isEmpty());
                if (drag && !profile) {
                    // Image zero last showed frame 0. Repair both steps plus
                    // the shadow and one pixel of filter padding on every side.
                    if (i == 2) CHECK(repair == QRect(17, 32, 106, 71));
                    if (i == 3 || i == 4 || i == 5 || i == 6 || i == 14 || i == 17)
                        CHECK(!repair.isEmpty());
                    if (i == 5 || i == 6) CHECK(repair.left() == 0);
                    if (i < 2 || i == 7 || i == 8 || (i >= 10 && i <= 13) || i == 15 || i == 16)
                        CHECK(repair.isEmpty());
                } else if (!probe && !profile && !occlusion && !cutout) {
                    if (i < 2 || i == 5 || i == 7 || i == 9 || i == 10 || i == 11 || i == 12)
                        CHECK(repair.isEmpty());
                    if (i == 16 || i == 17 || i == 18) CHECK(repair.isEmpty());
                    if (i == 2 || i == 3 || i == 4 || i == 15 || i == 20) CHECK(!repair.isEmpty());
                }
            }
            if (partial && occlusion) {
                const auto stats = Occlusion::apply(&window, profile || i != 16, repair, true);
                CHECK(stats.culled == expected);
                CHECK(stats.pixels == qint64(expected) * (profile ? extent.width() * extent.height() : 80 * 40));
                culled += stats.culled;
            }
            if (cutout && (partial || profile)) {
                const auto stats = Occlusion::apply(&window, profile || i != 9, repair, partial && (profile || i != 20));
                trimmed += stats.trimmed;
                skipped += stats.skippedPixels;
                covered += stats.coveredRepairs;
                if (profile) {
                    CHECK(stats.trimmed == (partial ? 6 : 0));
                    CHECK(stats.skippedPixels == (partial ? 6 * 930 * 640 : 0));
                } else {
                    if (i == 2) CHECK(repair == QRect(39, 27, 112, 72) && stats.skippedPixels == 70 * 48);
                    if (i == 4) CHECK(repair == QRect(79, 48, 7, 9) && stats.coveredRepairs == 1
                                      && stats.skippedPixels == 63 && stats.culled == 0);
                    if (i == 6 || i == 7 || i == 9 || i == 12 || i == 14) CHECK(!stats.skippedPixels);
                    if (i == 10) CHECK(stats.fragmented == 1 && !stats.trimmed);
                    if (i == 11) CHECK(stats.skippedPixels == 70 * 48 - 1);
                    if (i == 15) CHECK(stats.trimmed == 1);
                    if (i >= 16) CHECK(stats.skippedPixels == (i == 20 ? 0 : 70 * 48));
                }
            }
            control.render();
            if (profile && i + 1 < count) {
                control.endFrame();
                if (i >= 8) times.append(clock.nsecsElapsed());
                continue;
            }
            QRhiReadbackResult read;
            auto *updates = rhi->nextResourceUpdateBatch();
            updates->readBackTexture(QRhiReadbackDescription(out.texture.get()), &read);
            control.commandBuffer()->resourceUpdate(updates);
            control.endFrame();
            CHECK(rhi->finish() == QRhi::FrameOpSuccess);
            CHECK(read.data.size() == extent.width() * extent.height() * 4);
            frames.push_back(read.data);
        }
        if (profile) {
            std::sort(times.begin(), times.end());
            CHECK(times.size() == 60);
            std::printf("1920x1080 scene=%s mode=%s samples=60 median_ms=%.3f p95_ms=%.3f\n",
                        cutout ? "cutout" : occlusion ? "overlap" : drag ? "drag" : "client",
                        cutout ? (partial ? "trimmed" : "damage") :
                            partial ? (occlusion ? "culled" : "partial") : "full",
                        (times[29] + times[30]) / 2e6, times[56] / 1e6);
        } else if (cutout && partial) {
            std::printf("scene=cutout frames=%d partial=%d trimmed=%lld covered_repairs=%lld skipped=%lld\n",
                        count, partialCount, (long long)trimmed, (long long)covered, (long long)skipped);
        } else if (occlusion && partial) {
            std::printf("scene=overlap frames=%lld culled=%lld partial=%d\n",
                        (long long)frames.size(), (long long)culled, partialCount);
        } else if (probe) {
            QImage last(reinterpret_cast<const uchar *>(frames.last().constData()),
                        extent.width(), extent.height(), QImage::Format_RGBA8888);
            CHECK(last.pixelColor(25, 32) == QColor(Qt::green));
            CHECK(last.pixelColor(20, 32) == QColor(Qt::red));
        } else if (partial) {
            std::printf("scene=%s frames=%lld partial=%d full=%lld pixels_outside_clip=%lld\n",
                        drag ? "drag" : "client", (long long)frames.size(), partialCount,
                        (long long)frames.size() - partialCount, (long long)outside);
        }
        window.setRenderTarget({});
        control.invalidate();
    }
    return frames;
}

void testDirectScanout(QVulkanInstance &instance);

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    CHECK(qstrcmp(qVersion(), "6.12.0") == 0);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QVulkanInstance instance;
    const bool validate = app.arguments().contains("--sync-validation");
    const QByteArray layer("VK_LAYER_KHRONOS_validation");
    if (validate) {
        CHECK(instance.supportedLayers().contains(layer));
        instance.setLayers({layer});
    }
    instance.setApiVersion(std::min(instance.supportedApiVersion(), QVersionNumber(1, 3, 0)));
    instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    CHECK(instance.create());
    if (validate) {
        CHECK(instance.layers().contains(layer));
        CHECK(qgetenv("VK_LAYER_ENABLES").contains("VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT"));
        std::puts("Khronos Vulkan synchronization validation enabled");
    }
    testDirectScanout(instance);
    OutputDamage::Pending pending;
    pending.add(QRect(0, 0, 3, 4), true);
    CHECK(pending.take().isEmpty()); // Unknown initial image.
    pending.add(QRect(2, 3, 4, 5), true);
    pending.add(QRect(18, 15, 4, 5), true);
    CHECK(pending.take() == QRect(2, 3, 20, 17));
    pending.add(QRect(1, 1, 3, 4), false);
    pending.add(QRect(7, 9, 3, 4), true);
    CHECK(pending.take().isEmpty());
    pending.add(QRect(8, 9, 3, 4), true);
    pending.add({}, true);
    CHECK(pending.take().isEmpty());
    OutputDamage::History history;
    quint64 a = 0, b = 0, c = 0;
    CHECK(history.advance(extent, {1, 1, 2, 2}, a) == screen);
    CHECK(history.advance(extent, {2, 2, 4, 4}, b) == screen);
    CHECK(history.advance(extent, {12, 8, 4, 4}, a) == QRect(2, 2, 14, 10));
    CHECK(history.advance(extent, {5, 5, 3, 3}, c) == screen);
    CHECK(history.advance(extent, {5, 5, 3, 3}, b) == QRect(5, 5, 11, 7));
    CHECK(history.advance(extent, {-2, -2, 6, 6}, b) == QRect(0, 0, 4, 4));
    CHECK(history.advance(extent, {0, 0, 200, 180}, b) == screen);
    CHECK(history.advance({120, 80}, {1, 1, 5, 5}, b) == QRect(0, 0, 120, 80));
    for (int count : {2, 4, 6, 7}) {
        OutputDamage::History pool;
        quint64 last[7]{};
        for (int i = 0; i < count * 4; ++i) {
            const auto repair = pool.advance(extent, {i * 2, 10, 4, 8}, last[i % count]);
            if (i < count || count > 6) CHECK(repair == screen);
            else CHECK(repair == QRect((i - count + 1) * 2, 10, count * 2 + 2, 8));
        }
    }
    CHECK(OutputDamage::footprint({2, 3, 6, 7}, {40, 20}, QTransform::fromTranslate(0.5, 0.5))
          == QRect(1, 2, 9, 10));
    CHECK(OutputDamage::footprint({}, extent, QTransform::fromScale(2, 2)).isEmpty());
    for (auto scene : {Scene::Client, Scene::Drag, Scene::Occlusion, Scene::Cutout}) {
        const auto reference = render(instance, false, scene);
        const auto actual = render(instance, true, scene);
        CHECK(reference.size() == actual.size());
        for (int i = 0; i < reference.size(); ++i) {
            if (reference[i] != actual[i]) std::fprintf(stderr, "mismatch at frame %d\n", i);
            CHECK(reference[i] == actual[i]);
        }
    }
    render(instance, true, Scene::ScissorProbe);
    std::puts("pixel comparison, occlusion, retained scissor and buffer history passed");
    if (app.arguments().contains("--profile")) {
        for (auto scene : {Scene::Client, Scene::Drag, Scene::Occlusion, Scene::Cutout}) {
            const auto full = render(instance, false, scene, true);
            CHECK(full == render(instance, true, scene, true));
            CHECK(full == render(instance, true, scene, true));
            CHECK(full == render(instance, false, scene, true));
        }
    }
}
