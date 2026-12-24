#include <QGuiApplication>
#include <QVulkanWindow>
#include <QVulkanFunctions>
#include <QImage>
#include <QTimer>
#include <QDebug>

// The top band detects flipped imports. The center changes only after a real click.
class Window final : public QVulkanWindow {
public:
    QVulkanWindowRenderer *createRenderer() override;
    bool green=false;
    void mousePressEvent(QMouseEvent *) override { green=true;requestUpdate(); }
};
class Renderer final : public QVulkanWindowRenderer {
    Window *w;
public:
    explicit Renderer(Window *window):w(window) {}
    void initSwapChainResources() override {
        qInfo()<<"GPU:"<<w->physicalDeviceProperties()->deviceName<<"swapchain:"<<w->swapChainImageSize()
               <<"VkFormat"<<int(w->colorFormat());
    }
    void startNextFrame() override {
        auto *f=w->vulkanInstance()->deviceFunctions(w->device());
        auto cmd=w->currentCommandBuffer();
        auto size=w->swapChainImageSize();
        VkClearValue bg[2]{};
        bg[0].color.float32[w->green ? 1 : 2]=1;
        bg[0].color.float32[3]=1;
        bg[1].depthStencil.depth=1;
        VkRenderPassBeginInfo info{};
        info.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        info.renderPass=w->defaultRenderPass();
        info.framebuffer=w->currentFramebuffer();
        info.renderArea.extent={uint32_t(size.width()),uint32_t(size.height())};
        info.clearValueCount=2;
        info.pClearValues=bg;
        f->vkCmdBeginRenderPass(cmd,&info,VK_SUBPASS_CONTENTS_INLINE);
        VkClearAttachment top{};
        top.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        top.clearValue.color.float32[0]=top.clearValue.color.float32[3]=1;
        VkClearRect r{{{0,0},{uint32_t(size.width()),uint32_t(size.height()/4)}},0,1};
        f->vkCmdClearAttachments(cmd,1,&top,1,&r);
        f->vkCmdEndRenderPass(cmd);
        w->frameReady();
        w->requestUpdate();
    }
};
QVulkanWindowRenderer *Window::createRenderer() {return new Renderer(this);}
int main(int argc,char **argv) {
    if (argc==3) {
        QImage im(argv[1]);
        if(im.size()!=QSize(1024,640))return 2;
        auto top=im.pixelColor(512,100),mid=im.pixelColor(512,320);
        qInfo()<<"Pixels"<<top.name()<<mid.name();
        return top==QColor(Qt::red) && mid==QColor(argv[2]) ? 0:3;
    }
    QGuiApplication app(argc,argv);
    QVulkanInstance instance;
    if(!instance.create())return 4;
    Window w;
    w.setVulkanInstance(&instance);
#ifdef PLANUX_TEST_VK_FP16
    w.setPreferredColorFormats({VK_FORMAT_R16G16B16A16_SFLOAT});
#endif
    w.setFlag(Qt::FramelessWindowHint);
    w.resize(1024,640);
    w.show();
    QTimer::singleShot(25000,&app,&QCoreApplication::quit);
    return app.exec();
}
