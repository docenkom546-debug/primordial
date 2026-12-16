#pragma once

#include <cstdint>
#include <vector>

namespace primordial::engine {

struct HookEntry {
    const char* name{nullptr};
    void* target{nullptr};
    void* detour{nullptr};
    void** original{nullptr};
    bool enabled{false};
};

class HookManager {
public:
    HookManager() = default;
    ~HookManager();

    HookManager(const HookManager&) = delete;
    HookManager& operator=(const HookManager&) = delete;

    bool initialize() noexcept;
    void shutdown() noexcept;

    bool add_hook(const char* name, void* target, void* detour, void** original) noexcept;
    bool enable_all() noexcept;

private:
    bool initialized_{false};
    std::vector<HookEntry> hooks_;
};

} // namespace primordial::engine
