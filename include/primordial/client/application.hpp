#pragma once

#include "primordial/core/registry.hpp"
#include "primordial/engine/hooks.hpp"

#include <atomic>
#include <cstdint>

namespace primordial::client {

enum class DllStatus : std::uint32_t {
    initializing = 0,
    ready = 1,
    stopping = 2,
    stopped = 3,
    failed = 4
};

class Application {
public:
    explicit Application(void* module_handle) noexcept;
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool initialize() noexcept;
    void shutdown(bool process_terminating = false) noexcept;

    [[nodiscard]] engine::HookManager& hooks() noexcept { return hooks_; }
    [[nodiscard]] core::Registry<void*>& registry() noexcept { return registry_; }

private:
    void* module_{nullptr};
    std::atomic<bool> initialized_{false};
    engine::HookManager hooks_;
    core::Registry<void*> registry_;
};

} // namespace primordial::client
