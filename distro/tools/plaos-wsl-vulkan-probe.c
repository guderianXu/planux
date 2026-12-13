// Check the actual Wayland presentation path before starting the nested Qt scene.
#define _GNU_SOURCE
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <vulkan/vulkan.h>
#include <wayland-client.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int can_present(VkPhysicalDevice gpu, VkSurfaceKHR surface)
{
    uint32_t count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &count, NULL) != VK_SUCCESS || !count)
        return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, NULL);
    VkQueueFamilyProperties *queues = calloc(count, sizeof(*queues));
    if (!queues) return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, queues);
    int ok = 0;
    for (uint32_t i = 0; i < count && !ok; ++i) {
        VkBool32 supported = VK_FALSE;
        if (!(queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) ||
            vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &supported) != VK_SUCCESS ||
            !supported) continue;
        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queue = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = i,
            .queueCount = 1, .pQueuePriorities = &priority
        };
        const char *extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        const VkDeviceCreateInfo info = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue, .enabledExtensionCount = 1, .ppEnabledExtensionNames = &extension
        };
        VkDevice device;
        if (vkCreateDevice(gpu, &info, NULL, &device) == VK_SUCCESS) {
            vkDestroyDevice(device, NULL);
            ok = 1;
        }
    }
    free(queues);
    return ok;
}

static void on_global(void *data, struct wl_registry *registry, uint32_t id,
                      const char *interface, uint32_t version)
{
    struct wl_compositor **compositor = data;
    if (!*compositor && version && !strcmp(interface, wl_compositor_interface.name))
        *compositor = wl_registry_bind(registry, id, &wl_compositor_interface, 1);
}

static void on_remove(void *data, struct wl_registry *registry, uint32_t id)
{
    (void)data; (void)registry; (void)id;
}

int main(void)
{
    alarm(10);
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) return 1;
    struct wl_registry *registry = wl_display_get_registry(display);
    // A real wl_surface is required by the Wayland WSI. No window is mapped.
    struct wl_compositor *compositor = NULL;
    static const struct wl_registry_listener listener = { on_global, on_remove };
    wl_registry_add_listener(registry, &listener, &compositor);
    if (wl_display_roundtrip(display) < 0 || !compositor) return 1;
    struct wl_surface *window = wl_compositor_create_surface(compositor);
    if (!window) return 1;
    const VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                    .pApplicationName = "Plaos WSLg probe", .apiVersion = VK_API_VERSION_1_2 };
    const char *extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME };
    const VkInstanceCreateInfo info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app, .enabledExtensionCount = 2, .ppEnabledExtensionNames = extensions };
    VkInstance instance;
    if (vkCreateInstance(&info, NULL, &instance) != VK_SUCCESS) return 1;
    const VkWaylandSurfaceCreateInfoKHR create = { .sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR,
        .display = display, .surface = window };
    VkSurfaceKHR surface;
    if (vkCreateWaylandSurfaceKHR(instance, &create, NULL, &surface) != VK_SUCCESS) return 1;
    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, NULL) != VK_SUCCESS || !count) return 1;
    VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
    if (!devices || vkEnumeratePhysicalDevices(instance, &count, devices) != VK_SUCCESS) return 1;
    const char *adapter = getenv("MESA_D3D12_DEFAULT_ADAPTER_NAME");
    const VkPhysicalDeviceType order[] = { VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU,
                                           VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU };
    int status = 1;
    for (unsigned pass = 0; pass < 2 && status; ++pass) {
        for (uint32_t i = 0; i < count; ++i) {
            VkPhysicalDeviceIDProperties id = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
            VkPhysicalDeviceProperties2 props = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &id };
            vkGetPhysicalDeviceProperties2(devices[i], &props);
            const char *name = props.properties.deviceName;
            if (props.properties.deviceType != order[pass] || props.properties.apiVersion < VK_API_VERSION_1_2 ||
                (adapter && !strcasestr(name, adapter)) || strstr(name, "Basic Render") || strstr(name, "WARP") ||
                !can_present(devices[i], surface)) continue;
            // Qt selects by enumeration index. Shell checks the matching UUID independently.
            printf("%u ", i);
            for (unsigned j = 0; j < VK_UUID_SIZE; ++j) printf("%02x", id.deviceUUID[j]);
            printf(" %s\n", name);
            status = 0;
            break;
        }
    }
    free(devices);
    vkDestroySurfaceKHR(instance, surface, NULL);
    vkDestroyInstance(instance, NULL);
    wl_surface_destroy(window);
    wl_compositor_destroy(compositor);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return status;
}
