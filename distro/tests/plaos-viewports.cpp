// Actual Qt Quick scene, independent Vulkan targets and RGB readback.
#include "output_view.h"
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickItem>
#include <QQuickRenderTarget>
#include <QSGSimpleRectNode>
#include <QVulkanInstance>
#include <QtQuick/private/qquickitem_p.h>
#include <QtQuick/private/qquickrendercontrol_p.h>
#if QT_VERSION < QT_VERSION_CHECK(6, 6, 0)
#include <QtGui/private/qrhi_p.h>
#else
#include <rhi/qrhi.h>
#endif
#include <cassert>

class Scene : public QQuickItem {
public:
    explicit Scene(QQuickItem *parent) : QQuickItem(parent) {
        setSize({160,60});
        setFlag(ItemHasContents);
    }
    QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override {
        if (node) return node;
        node = new QSGNode;
        node->appendChildNode(new QSGSimpleRectNode({0,0,80,60},Qt::red));
        node->appendChildNode(new QSGSimpleRectNode({80,0,80,60},Qt::green));
        node->appendChildNode(new QSGSimpleRectNode({70,20,20,20},Qt::blue));
        return node;
    }
};
int main(int argc, char **argv)
{
    QGuiApplication app(argc,argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QVulkanInstance instance;
    instance.setApiVersion(QVersionNumber(1, 1));
    assert(instance.create());
    QQuickRenderControl control;
    QQuickWindow window(&control);
    window.setVulkanInstance(&instance);
    window.resize(160,60);
    window.contentItem()->setClip(true);
    window.contentItem()->setSize(window.size());
    Scene scene(window.contentItem());
    assert(control.initialize());
    auto *rc = QQuickRenderControlPrivate::get(&control);
    auto *rhi = rc->rhi;
    assert(rhi && rhi->backend()==QRhi::Vulkan);
    auto render = [&](QRect logical, QSize pixels) {
        std::unique_ptr<QRhiTexture> texture(rhi->newTexture(QRhiTexture::RGBA8,pixels,1,
            QRhiTexture::RenderTarget|QRhiTexture::UsedAsTransferSource));
        assert(texture->create());
        std::unique_ptr<QRhiRenderBuffer> depth(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil,pixels,1));
        assert(depth->create());
        std::unique_ptr<QRhiTextureRenderTarget> target(rhi->newTextureRenderTarget(
            QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()),depth.get())));
        std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(pass.get());
        assert(target->create());
        window.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target.get()));
        control.polishItems();
        control.beginFrame();
        control.sync();
        auto *root = QQuickItemPrivate::get(window.contentItem())->itemNodeInstance;
        assert(root);
        auto matrix = root->matrix();
        renderOutputView(&control,root,logical,pixels);
        assert(root->matrix()==matrix && scene.position()==QPointF(0,0));
        QRhiReadbackResult result;
        auto *batch = rhi->nextResourceUpdateBatch();
        batch->readBackTexture(QRhiReadbackDescription(texture.get()),&result);
        rc->cb->resourceUpdate(batch);
        control.endFrame();
        rhi->finish();
        assert(result.pixelSize==pixels);
        QImage image(reinterpret_cast<const uchar *>(result.data.constData()),pixels.width(),pixels.height(),
                     QImage::Format_RGBA8888);
        auto copy = image.copy();
        window.setRenderTarget({});
        target.reset();
        return copy;
    };
    auto left = render({0,0,80,60},{80,60});
    auto right = render({80,0,80,60},{120,90});
    auto crop = render({70,20,20,20},{40,40});
    auto again = render({0,0,80,60},{80,60});
    assert(left.pixelColor(0,30)==Qt::red && left.pixelColor(79,30)==Qt::blue);
    assert(right.pixelColor(0,45)==Qt::blue && right.pixelColor(14,45)==Qt::blue);
    assert(right.pixelColor(15,45)==Qt::green && right.pixelColor(119,45)==Qt::green);
    assert(crop.pixelColor(0,0)==Qt::blue && crop.pixelColor(39,39)==Qt::blue);
    assert(left==again);
    // The offscreen window has no platform resize event to resize its clip.
    // Match the compositor's explicit content size on unplug and reconnect.
    window.resize(80,60);
    window.contentItem()->setSize(window.size());
    assert(render({0,0,80,60},{80,60})==left);
    window.resize(160,60);
    window.contentItem()->setSize(window.size());
    assert(render({80,0,80,60},{120,90})==right);
    QImage canvas;
    assert(appendOutputCapture(canvas,{160,80},{80,20,80,60},right));
    assert(appendOutputCapture(canvas,{160,80},{0,0,80,60},left));
    assert(canvas.pixelColor(79,35)==Qt::blue && canvas.pixelColor(80,45)==Qt::blue);
    assert(canvas.pixelColor(100,45)==Qt::green && canvas.pixelColor(0,0)==Qt::red);
    assert(canvas.pixelColor(80,19)==Qt::black && canvas.pixelColor(0,60)==Qt::black);
    assert(!appendOutputCapture(canvas,{160,80},{0,0,1,1},{}));
    assert(!appendOutputCapture(canvas,{160,80},{100,0,80,60},right));
    control.invalidate();
    qInfo("Qt Quick Vulkan per-output 1x, 1.5x, 2x, cross-screen edges, viewport restore and capture passed");
}
