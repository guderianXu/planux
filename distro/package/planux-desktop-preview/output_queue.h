#pragma once
#include <mutex>
#include <cstdint>

// Vulkan requires host-side exclusion on a VkQueue, including queue waits.
// The scene, imported Wayland buffers and (on small GPUs) a display use 0.
namespace DisplayGpu {
inline constexpr unsigned maxQueues = 65;
inline std::mutex &queueLock(unsigned index) {
    static std::mutex locks[maxQueues];
    return locks[index];
}
inline unsigned queueFor(unsigned index, unsigned count, unsigned heads) {
    // Primary Quick records on 0. Give its final pass a separate queue only
    // when every other scene can still get a queue of its own.
    return (index + unsigned(count > heads)) % count;
}
}
