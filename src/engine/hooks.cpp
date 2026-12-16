#include "primordial/engine/hooks.hpp"

#include <MinHook.h>

namespace primordial::engine {

HookManager::~HookManager() {
    shutdown();
}

bool HookManager::initialize() noexcept {
    if (initialized_) {
        return true;
    }
    if (MH_Initialize() != MH_OK) {
        return false;
    }
    initialized_ = true;
    return true;
}

void HookManager::shutdown() noexcept {
    if (!initialized_) {
        return;
    }
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    hooks_.clear();
    initialized_ = false;
}

bool HookManager::add_hook(const char* name, void* target, void* detour, void** original) noexcept {
    if (!initialized_ || !target || !detour) {
        return false;
    }
    if (MH_CreateHook(target, detour, original) != MH_OK) {
        return false;
    }
    hooks_.push_back({name, target, detour, original, false});
    return true;
}

bool HookManager::enable_all() noexcept {
    if (!initialized_) {
        return false;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        return false;
    }
    for (auto& entry : hooks_) {
        entry.enabled = true;
    }
    return true;
}

} // namespace primordial::engine
