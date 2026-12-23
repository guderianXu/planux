// Two synthetic clients and one output image. No Wayland producer or KMS.
#include "vulkan_dmabuf_import.h"
#include "producer_fence_readiness.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #expr); std::exit(1); \
} } while (0)

static unsigned commands, fences;
static bool failFence;
extern "C" {
decltype(vkAllocateCommandBuffers) __real_vkAllocateCommandBuffers;
decltype(vkCreateFence) __real_vkCreateFence;

VkResult __wrap_vkAllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *info,
                                        VkCommandBuffer *out)
{
    commands += info->commandBufferCount;
    return __real_vkAllocateCommandBuffers(device, info, out);
}

VkResult __wrap_vkCreateFence(VkDevice device, const VkFenceCreateInfo *info,
                              const VkAllocationCallbacks *allocator, VkFence *out)
{
    if (failFence) return VK_ERROR_OUT_OF_HOST_MEMORY;
    ++fences;
    return __real_vkCreateFence(device, info, allocator, out);
}
}

// Real multi-planar Vulkan images with synthetic decoder data. The software
// device exercises the fallback copy, not the driver's compression codec.
static void checkVideoCopy(VkPhysicalDevice gpu, VkDevice device, VkQueue queue,
                           VkCommandPool pool, uint32_t family, bool wide)
{
    VkFormat formats[] = {
        wide ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16 : VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
        wide ? VK_FORMAT_R16_UNORM : VK_FORMAT_R8_UNORM,
        wide ? VK_FORMAT_R16G16_UNORM : VK_FORMAT_R8G8_UNORM};
    VkFormatProperties support{};
    vkGetPhysicalDeviceFormatProperties(gpu,formats[0],&support);
    constexpr auto transfers = VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if ((support.optimalTilingFeatures & transfers) != transfers) {
        std::printf("SKIP multi-planar transfer unavailable for %u\n", formats[0]);
        return;
    }
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
    auto allocate = [&](VkMemoryRequirements req,VkMemoryPropertyFlags flags,bool external) {
        VkExportMemoryAllocateInfo exportInfo{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
        exportInfo.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        if (external) info.pNext=&exportInfo;
        info.allocationSize=req.size;
        for (;info.memoryTypeIndex<mem.memoryTypeCount;++info.memoryTypeIndex)
            if ((req.memoryTypeBits & (1u<<info.memoryTypeIndex)) &&
                (mem.memoryTypes[info.memoryTypeIndex].propertyFlags & flags)==flags) break;
        CHECK(info.memoryTypeIndex<mem.memoryTypeCount);
        VkDeviceMemory result{};
        CHECK(vkAllocateMemory(device,&info,nullptr,&result)==VK_SUCCESS);
        return result;
    };
    VkImage images[3]{};
    VkDeviceMemory allocations[3]{};
    VkMemoryRequirements req{};
    for (unsigned i=0;i<3;++i) {
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        if (!i) info.pNext=&ext;
        info.format=formats[i];
        info.imageType=VK_IMAGE_TYPE_2D;
        info.extent=i==2 ? VkExtent3D{16,8,1} : VkExtent3D{32,16,1};
        info.arrayLayers=info.mipLevels=1;
        info.samples=VK_SAMPLE_COUNT_1_BIT;
        info.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (i) info.usage|=VK_IMAGE_USAGE_SAMPLED_BIT;
        CHECK(vkCreateImage(device,&info,nullptr,&images[i])==VK_SUCCESS);
        vkGetImageMemoryRequirements(device,images[i],&req);
        allocations[i]=allocate(req,0,!i);
        CHECK(vkBindImageMemory(device,images[i],allocations[i],0)==VK_SUCCESS);
    }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size=4096;
    bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer staging{};
    CHECK(vkCreateBuffer(device,&bi,nullptr,&staging)==VK_SUCCESS);
    vkGetBufferMemoryRequirements(device,staging,&req);
    auto memory=allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,false);
    CHECK(vkBindBufferMemory(device,staging,memory,0)==VK_SUCCESS);
    void *mapped=nullptr;
    CHECK(vkMapMemory(device,memory,0,bi.size,0,&mapped)==VK_SUCCESS);
    auto *bytes=static_cast<unsigned char *>(mapped);
    const unsigned luma=wide ? 1024 : 512;
    for (unsigned i=0;i<luma*3/2;++i)
        bytes[i]=(i*31+i/13+17) & ((wide && !(i&1)) ? 0xc0 : 0xff);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool=pool;
    ai.commandBufferCount=1;
    VkCommandBuffer cb{};
    CHECK(vkAllocateCommandBuffers(device,&ai,&cb)==VK_SUCCESS);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    auto submit=[&] {
        CHECK(vkEndCommandBuffer(cb)==VK_SUCCESS);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount=1;
        si.pCommandBuffers=&cb;
        CHECK(vkQueueSubmit(queue,1,&si,{})==VK_SUCCESS && vkQueueWaitIdle(queue)==VK_SUCCESS);
    };
    CHECK(vkBeginCommandBuffer(cb,&begin)==VK_SUCCESS);
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image=images[0];
    b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0,0,nullptr,0,nullptr,1,&b);
    VkBufferImageCopy regions[2]{};
    for (unsigned i=0;i<2;++i) {
        regions[i].bufferOffset=i*luma;
        regions[i].imageSubresource={i ? VK_IMAGE_ASPECT_PLANE_1_BIT : VK_IMAGE_ASPECT_PLANE_0_BIT,0,0,1};
        regions[i].imageExtent={32u>>i,16u>>i,1};
    }
    vkCmdCopyBufferToImage(cb,staging,images[0],b.newLayout,2,regions);
    b.oldLayout=b.newLayout;
    b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    b.srcAccessMask=b.dstAccessMask;
    b.dstAccessMask=0;
    b.srcQueueFamilyIndex=family;
    b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_FOREIGN_EXT;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0,0,nullptr,0,nullptr,1,&b);
    submit();
    VulkanOwnershipSubmission pending;
    VideoCopy copy{{images[1],images[2]},{32,16}};
    CHECK(beginVideoCopy(device,queue,pool,family,images[0],copy,&pending,nullptr));
    CHECK(vkWaitForFences(device,1,&pending.fence,VK_TRUE,5000000000ULL)==VK_SUCCESS);
    retireVulkanImageOwnershipBarrier(device,pool,&pending);
    destroyVulkanImageOwnershipBarrier(device,pool,&pending);
    CHECK(vkResetCommandBuffer(cb,0)==VK_SUCCESS && vkBeginCommandBuffer(cb,&begin)==VK_SUCCESS);
    for (unsigned i=0;i<2;++i) {
        b.image=images[i+1];
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
        b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,nullptr,0,nullptr,1,&b);
        regions[i].imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        regions[i].bufferOffset+=2048;
        vkCmdCopyImageToBuffer(cb,b.image,b.newLayout,staging,1,&regions[i]);
    }
    VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    read.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    read.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&read,0,nullptr,0,nullptr);
    submit();
    for (unsigned i=0;i<luma*3/2;++i) CHECK(bytes[i]==bytes[i+2048]);
    std::printf("%s Vulkan two-plane GPU fallback byte comparison passed\n",wide ? "P010" : "NV12");
    vkFreeCommandBuffers(device,pool,1,&cb);
    vkUnmapMemory(device,memory);
    vkDestroyBuffer(device,staging,nullptr);
    vkFreeMemory(device,memory,nullptr);
    for (unsigned i=0;i<3;++i) {
        vkDestroyImage(device,images[i],nullptr);
        vkFreeMemory(device,allocations[i],nullptr);
    }
}

int main()
{
    // Simulate a retired wl_buffer between two resize commits. The previous
    // imported image can survive only as the unchanged, visible, pinned front.
    for (unsigned mask = 0; mask < 64; ++mask) {
        const bool keep = canKeepRetiredFrame(mask & 1, mask & 2, mask & 4,
                                               mask & 8, mask & 16, mask & 32, 9, 9);
        CHECK(keep == (mask == 63));
    }
    CHECK(!canKeepRetiredFrame(true, true, true, true, true, true, 9, 10));
    CHECK(!canRetainProducerFrame(ProducerFenceReadiness::Pending, true, true));
    CHECK(!canRetainProducerFrame(ProducerFenceReadiness::Failed, false, true));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instanceInfo.pApplicationInfo = &app;
    VkInstance instance{};
    CHECK(vkCreateInstance(&instanceInfo, nullptr, &instance) == VK_SUCCESS);
    uint32_t count = 0;
    CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr) == VK_SUCCESS && count);
    std::vector<VkPhysicalDevice> devices(count);
    CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()) == VK_SUCCESS);
    const auto physical = devices.front();
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physical, &props);
    std::printf("device=%s type=%d\n", props.deviceName, props.deviceType);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
    uint32_t family = 0;
    while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    CHECK(family < count);
    const float priority = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    const char *extensions[] = {VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
                                VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME};
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.pQueueCreateInfos = &qi;
    di.queueCreateInfoCount = 1;
    di.enabledExtensionCount = 2;
    di.ppEnabledExtensionNames = extensions;
    VkDevice device{};
    CHECK(vkCreateDevice(physical, &di, nullptr, &device) == VK_SUCCESS);
    VkQueue queue{};
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = family;
    VkCommandPool pool{};
    CHECK(vkCreateCommandPool(device, &pi, nullptr, &pool) == VK_SUCCESS);
    checkVideoCopy(physical,device,queue,pool,family,false);
    checkVideoCopy(physical,device,queue,pool,family,true);
    struct Image { VkImage image; VkDeviceMemory memory; } images[3]{};
    for (auto &resource : images) {
        VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.pNext = &external;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_B8G8R8A8_UNORM;
        info.extent = {16, 16, 1};
        info.arrayLayers = info.mipLevels = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = &resource == &images[2] ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                                             : VK_IMAGE_USAGE_SAMPLED_BIT;
        CHECK(vkCreateImage(device, &info, nullptr, &resource.image) == VK_SUCCESS);
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, resource.image, &req);
        CHECK(req.memoryTypeBits);
        VkExportMemoryAllocateInfo exportInfo{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
        exportInfo.handleTypes = external.handleTypes;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.pNext = &exportInfo;
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = __builtin_ctz(req.memoryTypeBits);
        CHECK(vkAllocateMemory(device, &alloc, nullptr, &resource.memory) == VK_SUCCESS);
        CHECK(vkBindImageMemory(device, resource.image, resource.memory, 0) == VK_SUCCESS);
    }

    VulkanOwnershipSubmission pending;
    QString error;
    auto begin = [&](VkImage image, bool acquire) {
        return beginVulkanClientOwnershipBarrier(device, queue, pool, family, image,
                                                 acquire, &pending, &error);
    };
    failFence = true;
    CHECK(!begin(images[0].image, true));
    CHECK(!pending.inFlight && !pending.command && !pending.fence && !error.isEmpty());
    failFence = false;
    constexpr unsigned transfers = 512;
    for (bool reuse : {false, true}) {
        commands = fences = 0;
        for (unsigned i = 0; i < transfers; ++i) {
            const auto image = images[(i / 2) % 2].image;
            const bool acquire = (i % 2 == 0);
            CHECK(begin(image, acquire));
            CHECK(pending.inFlight && pending.command && pending.fence);
            if (i == 0) {
                const auto saved = pending;
                CHECK(!begin(image, !acquire));
                CHECK(pending.inFlight && pending.command == saved.command && pending.fence == saved.fence);
            }
            CHECK(vkWaitForFences(device, 1, &pending.fence, VK_TRUE, 5000000000ULL) == VK_SUCCESS);
            CHECK(pollVulkanImageOwnershipBarrier(device, pending) == VK_SUCCESS);
            retireVulkanImageOwnershipBarrier(device, pool, &pending);
            CHECK(!pending.inFlight);
            if (!reuse) destroyVulkanImageOwnershipBarrier(device, pool, &pending);
        }
        destroyVulkanImageOwnershipBarrier(device, pool, &pending);
        CHECK(!pending.inFlight && !pending.command && !pending.fence);
        std::printf("reuse=%d transfers=%u command_allocations=%u fence_creations=%u\n",
                    reuse, transfers, commands, fences);
        CHECK(commands == (reuse ? 1u : transfers) && fences == commands);
    }
    // Scanout shares the allocation code but keeps its own layouts and family.
    commands = fences = 0;
    for (bool acquire : {true, false}) {
        CHECK(beginVulkanImageOwnershipBarrier(device, queue, pool, family, images[2].image,
            acquire ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
            VK_IMAGE_LAYOUT_GENERAL, acquire, &pending, &error));
        CHECK(vkWaitForFences(device, 1, &pending.fence, VK_TRUE, 5000000000ULL) == VK_SUCCESS);
        retireVulkanImageOwnershipBarrier(device, pool, &pending);
    }
    CHECK(commands == 1 && fences == 1);
    destroyVulkanImageOwnershipBarrier(device, pool, &pending);
    for (auto &resource : images) {
        vkDestroyImage(device, resource.image, nullptr);
        vkFreeMemory(device, resource.memory, nullptr);
    }
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
}
