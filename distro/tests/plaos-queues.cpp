// Exercise logical device negotiation even on a single-queue software ICD.
#include "output_device.h"
#include <cassert>
#include <cstring>

static unsigned capacity, requested, destroyed;
static bool reject;
static VkDevice fake = reinterpret_cast<VkDevice>(&capacity);

extern "C" {
void vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice, uint32_t *n, VkQueueFamilyProperties *out)
{
    if (!out) { *n = 3; return; }
    assert(*n == 3);
    out[0].queueFlags = VK_QUEUE_TRANSFER_BIT;
    out[0].queueCount = 128;
    out[1].queueFlags = VK_QUEUE_GRAPHICS_BIT;
    out[1].queueCount = 1;
    out[2].queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    out[2].queueCount = capacity;
}
void vkGetPhysicalDeviceProperties(VkPhysicalDevice, VkPhysicalDeviceProperties *props)
{ props->apiVersion = VK_API_VERSION_1_3; }
void vkGetPhysicalDeviceFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2 *features)
{ features->features.samplerAnisotropy = VK_TRUE; }
VkResult vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo *info, const VkAllocationCallbacks *, VkDevice *out)
{
    assert(info->queueCreateInfoCount == 1);
    const auto &family = info->pQueueCreateInfos[0];
    assert(family.queueFamilyIndex == 2);
    requested = family.queueCount;
    assert(family.pQueuePriorities[requested-1] == 1.f);
    assert(info->enabledExtensionCount == 1 && !strcmp(info->ppEnabledExtensionNames[0], "VK_KHR_external_memory_fd"));
    assert(static_cast<const VkPhysicalDeviceFeatures2 *>(info->pNext)->features.samplerAnisotropy);
    if (reject) return VK_ERROR_INITIALIZATION_FAILED;
    *out = fake;
    return VK_SUCCESS;
}
void vkDestroyDevice(VkDevice device, const VkAllocationCallbacks *)
{ assert(device == fake); ++destroyed; }
}

int main()
{
    DisplayGpu::Device device;
    auto create = [&] {
        return device.create({}, {"VK_KHR_external_memory_fd","VK_optional"},
            {VkExtensionProperties{"VK_KHR_external_memory_fd",1}}, VK_API_VERSION_1_3);
    };
    capacity = 1;
    assert(!create() && !requested && device.count==1);
    capacity = 3;
    reject = true;
    assert(!create() && requested==3 && device.count==1 && !device.device);
    reject = false;
    assert(create() && device.count==3 && device.family==2);
    assert(DisplayGpu::queueFor(0,3,2)==1 && DisplayGpu::queueFor(1,3,2)==2);
    assert(DisplayGpu::queueFor(0,2,2)==0 && DisplayGpu::queueFor(1,2,2)==1);
    assert(DisplayGpu::queueFor(0,1,2)==0 && DisplayGpu::queueFor(1,1,2)==0);
    device.destroy();
    capacity = 96;
    assert(create() && requested==DisplayGpu::maxQueues);
    device.destroy();
    assert(destroyed==2);
    qInfo("Vulkan device negotiation passed: graphics family, queue limits and driver rejection");
}
