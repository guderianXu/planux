// Exercise the packaged QRhi output pass on Vulkan, without DRM or a session.
#include "output_color_pass.h"
#include <QGuiApplication>
#include <QImage>
#include <QVulkanInstance>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <cassert>
#include <memory>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QVulkanInstance instance;
    instance.setApiVersion(QVersionNumber(1, 1));
    instance.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    if (!instance.create()) return 1;
    QRhiVulkanInitParams init;
    init.inst = &instance;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::Vulkan, &init));
    assert(rhi);
    const QSize physical(16, 8);
    std::unique_ptr<QRhiTexture> texture(rhi->newTexture(QRhiTexture::RGBA8, physical, 1,
        QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    assert(texture->create());
    std::unique_ptr<QRhiRenderBuffer> depth(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, physical, 1));
    assert(depth->create());
    std::unique_ptr<QRhiTextureRenderTarget> target(rhi->newTextureRenderTarget(
        QRhiTextureRenderTargetDescription(QRhiColorAttachment(texture.get()), depth.get())));
    std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
    target->setRenderPassDescriptor(pass.get());
    assert(target->create());

    QImage source(8,4,QImage::Format_RGBA8888);
    source.fill(Qt::green);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            source.setPixelColor(x, y, x < 2 && y < 2 ? Qt::red : Qt::blue);
    OutputColor::Pass transform;
    QVariantList halves{QVariantMap{{"source", QRect(0,0,5,4)}}, QVariantMap{{"source", QRect(5,0,3,4)}}};
    qreal fraction = 1.5;
    assert(OutputColor::scaleViews({8,4}, fraction, halves, 8192) == QSize(12,6));
    assert(halves[0].toMap()["source"].toRect().right()+1 == halves[1].toMap()["source"].toRect().left());
    qreal limited = 3;
    assert(OutputColor::scaleViews({4096,2048}, limited, halves, 8192) == QSize(8192,4096));
    assert(limited == 2);
    for (const auto &[angle, hidpi] : {std::pair{0,false}, {90,false}, {180,false}, {270,false}, {0,true}}) {
        QVariantList views{
            QVariantMap{{"source",QRect(4,0,4,4)},{"target",QRect(0,0,8,8)},{"rotation",0}},
            QVariantMap{{"source",QRect(0,0,4,4)},{"target",QRect(8,0,8,8)},{"rotation",angle}}
        };
        qreal density = hidpi ? 2 : 1;
        const auto scene = OutputColor::scaleViews(source.size(), density, views, 8192);
        if (hidpi) {
            source = source.scaled(scene);
            // One physical pixel per stripe. A logical-resolution pass loses this detail.
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    source.setPixelColor(x, y, x % 2 ? Qt::red : Qt::blue);
        }
        assert(transform.prepare(rhi.get(), target.get(), depth.get(), {}, scene, views));
        QRhiCommandBuffer *cmd = nullptr;
        assert(rhi->beginOffscreenFrame(&cmd) == QRhi::FrameOpSuccess);
        auto *upload = rhi->nextResourceUpdateBatch();
        upload->uploadTexture(transform.sceneTexture(), source);
        cmd->resourceUpdate(upload);
        transform.record(cmd, target.get());
        QRhiReadbackResult result;
        auto *readback = rhi->nextResourceUpdateBatch();
        readback->readBackTexture(QRhiReadbackDescription(texture.get()), &result);
        cmd->resourceUpdate(readback);
        assert(rhi->endOffscreenFrame() == QRhi::FrameOpSuccess);
        assert(result.pixelSize == physical);
        QImage image(reinterpret_cast<const uchar *>(result.data.constData()), 16, 8, QImage::Format_RGBA8888);
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) assert(image.pixelColor(x,y) == QColor(Qt::green));
        if (hidpi) {
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) assert(image.pixelColor(8+x,y) == source.pixelColor(x,y));
            continue;
        }
        for (int x : {0,7}) for (int y : {0,7}) {
            const bool red = (x == (angle == 90 || angle == 180 ? 7 : 0)) && (y == (angle >= 180 ? 7 : 0));
            assert(image.pixelColor(8+x,y) == QColor(red ? Qt::red : Qt::blue));
        }
    }
    target.reset();
    qInfo("Vulkan readback passed: two views, 2x single-pixel stripes, fractional edges, four rotations");
}
