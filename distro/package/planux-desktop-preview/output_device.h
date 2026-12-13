#pragma once
#include "output_queue.h"
#include <vulkan/vulkan.h>
#include <QByteArrayList>
#include <QVector>
#include <algorithm>

namespace DisplayGpu {
// QRhi normally creates just one queue. Import a device with extra queues
// from the same family, so shared scene textures need no family transfers.
// Keep unused queues for dock changes without rebuilding the Wayland device.
struct Device {
    VkDevice device = VK_NULL_HANDLE;
    unsigned family = 0, count = 1;

    bool create(VkPhysicalDevice physical, const QByteArrayList &extensions,
                const QVector<VkExtensionProperties> &available, uint32_t apiVersion)
    {
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
        QVector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, families.data());
        uint32_t capacity = 1;
        for (unsigned i = 0; i < n; ++i) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && families[i].queueCount > capacity) {
                family = i;
                capacity = families[i].queueCount;
            }
        }
        if (capacity == 1) return false; // Keep Qt's own device.
        QVector<const char *> enabled;
        for (const auto &name : extensions) {
            for (const auto &extension : available)
                if (name == extension.extensionName) { enabled.append(name.constData()); break; }
        }
        const unsigned requested = std::min(capacity, maxQueues);
        QVector<float> priorities(requested, 1.f);
        VkDeviceQueueCreateInfo queues{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queues.queueFamilyIndex = family;
        queues.queueCount = requested;
        queues.pQueuePriorities = priorities.constData();
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physical, &props);
        const auto api = std::min(apiVersion, props.apiVersion);
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        if (api < VK_API_VERSION_1_1) return false;
        if (api >= VK_API_VERSION_1_2) { features.pNext = &f11; f11.pNext = &f12; }
        if (api >= VK_API_VERSION_1_3) f12.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(physical, &features);
        features.features.robustBufferAccess = VK_FALSE;
        f13.robustImageAccess = VK_FALSE;
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queues;
        info.enabledExtensionCount = uint32_t(enabled.size());
        info.ppEnabledExtensionNames = enabled.constData();
        info.pNext = &features;
        VkDevice created{};
        if (vkCreateDevice(physical, &info, nullptr, &created) != VK_SUCCESS) return false;
        device = created;
        count = requested;
        return true;
    }
    void destroy() {
        if (device) vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
        count = 1;
    }
};
}
