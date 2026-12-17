#include "module_pin.hpp"

#include <atomic>
#include <mutex>
#include <shared_mutex>

namespace
{
    std::shared_mutex g_mutex;
    std::atomic<int> g_instance_id{0};

    int __cdecl BridgeCallback()
    {
        std::shared_lock<std::shared_mutex> lock(g_mutex);
        return g_instance_id.load(std::memory_order_acquire);
    }
} // namespace

extern "C"
{
    using BridgeCallbackFn = int(__cdecl*)();

    __declspec(dllexport) bool __cdecl test_bridge_start(int instance_id)
    {
        const bool pinned = LoggingTracker::PinModuleByAddress(
            reinterpret_cast<const void*>(&BridgeCallback));
        std::unique_lock<std::shared_mutex> lock(g_mutex);
        g_instance_id.store(instance_id, std::memory_order_release);
        return pinned;
    }

    __declspec(dllexport) void __cdecl test_bridge_stop()
    {
        std::unique_lock<std::shared_mutex> lock(g_mutex);
        g_instance_id.store(0, std::memory_order_release);
    }

    __declspec(dllexport) BridgeCallbackFn __cdecl test_bridge_get_callback()
    {
        return &BridgeCallback;
    }
}
