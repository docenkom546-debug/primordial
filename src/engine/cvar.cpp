#include "primordial/engine/cvar.hpp"
#include "primordial/engine/interfaces.hpp"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace primordial::engine {

namespace {

template <typename Fn>
Fn get_vfunc(void* instance, std::size_t index) noexcept {
    void** vtable = *reinterpret_cast<void***>(instance);
    return reinterpret_cast<Fn>(vtable[index]);
}

// Verified in CS:GO 1.38.8.1 client.dll (0x102be49e..0x102be50f) and Skeet normalized_air_final.cpp:
// Follow ConVar::m_pParent (+0x1C) to root, then XOR-decode m_fValue (+0x2C) / m_nValue (+0x30).
[[nodiscard]] const std::uint8_t* convar_root(const void* raw) noexcept {
    if (!raw) {
        return nullptr;
    }
    const auto* cur = reinterpret_cast<const std::uint8_t*>(raw);
    for (int depth = 0; depth < 8; ++depth) {
        const auto* parent = *reinterpret_cast<const std::uint8_t* const*>(cur + 0x1C);
        if (!parent || parent == cur) {
            return cur;
        }
        cur = parent;
    }
    return cur;
}

} // namespace

float ConVar::get_float() const noexcept {
    const auto* root = convar_root(raw_);
    if (!root) {
        return 0.0f;
    }
    const std::uint32_t encoded = *reinterpret_cast<const std::uint32_t*>(root + 0x2C);
    const std::uint32_t decoded =
        encoded ^ static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(root));
    const float value = std::bit_cast<float>(decoded);
    return std::isfinite(value) ? value : 0.0f;
}

std::int32_t ConVar::get_int() const noexcept {
    const auto* root = convar_root(raw_);
    if (!root) {
        return 0;
    }
    const std::uint32_t encoded = *reinterpret_cast<const std::uint32_t*>(root + 0x30);
    const std::uint32_t decoded =
        encoded ^ static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(root));
    return static_cast<std::int32_t>(decoded);
}

void ConVar::set_value(const char* value) const noexcept {
    if (!raw_ || !value) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const char*);
    get_vfunc<Fn>(raw_, 14)(raw_, value);
}

void ConVar::set_value(float value) const noexcept {
    if (!raw_) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float);
    get_vfunc<Fn>(raw_, 15)(raw_, value);
}

void ConVar::set_value(std::int32_t value) const noexcept {
    if (!raw_) {
        return;
    }
    using Fn = void(__thiscall*)(void*, std::int32_t);
    get_vfunc<Fn>(raw_, 16)(raw_, value);
}

bool CvarManager::initialize() noexcept {
    cvar_ = get_interface("vstdlib.dll", "VEngineCvar007");
    if (!cvar_) {
        return false;
    }
    var_sv_friction_ = find_var("sv_friction");
    var_sv_stopspeed_ = find_var("sv_stopspeed");
    var_sv_accelerate_ = find_var("sv_accelerate");
    var_sv_airaccelerate_ = find_var("sv_airaccelerate");
    var_sv_accelerate_use_weapon_speed_ = find_var("sv_accelerate_use_weapon_speed");
    var_sv_maxspeed_ = find_var("sv_maxspeed");
    return true;
}

ConVar CvarManager::find_var(const char* name) const noexcept {
    if (!cvar_ || !name) {
        return ConVar{};
    }
    void** vtable = *reinterpret_cast<void***>(cvar_);
    if (!vtable || !vtable[15]) {
        return ConVar{};
    }
    using Fn = void*(__thiscall*)(void*, const char*);
    return ConVar{get_vfunc<Fn>(cvar_, 15)(cvar_, name)};
}

float CvarManager::get_float(const char* name, float fallback) const noexcept {
    const ConVar var = find_var(name);
    return var.valid() ? var.get_float() : fallback;
}

std::int32_t CvarManager::get_int(const char* name, std::int32_t fallback) const noexcept {
    const ConVar var = find_var(name);
    return var.valid() ? var.get_int() : fallback;
}

float CvarManager::sv_friction() const noexcept {
    return var_sv_friction_.valid() ? var_sv_friction_.get_float() : 5.2f;
}

float CvarManager::sv_stopspeed() const noexcept {
    return var_sv_stopspeed_.valid() ? var_sv_stopspeed_.get_float() : 80.0f;
}

float CvarManager::sv_accelerate() const noexcept {
    return var_sv_accelerate_.valid() ? var_sv_accelerate_.get_float() : 5.5f;
}

float CvarManager::sv_airaccelerate() const noexcept {
    if (!var_sv_airaccelerate_.valid()) {
        return 12.0f;
    }
    const float v = var_sv_airaccelerate_.get_float();
    return (v > 0.0f && v < 10000.0f) ? v : 12.0f;
}

bool CvarManager::sv_accelerate_use_weapon_speed() const noexcept {
    return var_sv_accelerate_use_weapon_speed_.valid()
               ? (var_sv_accelerate_use_weapon_speed_.get_int() != 0)
               : true;
}

float CvarManager::sv_maxspeed() const noexcept {
    return var_sv_maxspeed_.valid() ? var_sv_maxspeed_.get_float() : 320.0f;
}

void CvarManager::console_color_printf(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                       std::uint8_t a, const char* text) const noexcept {
    if (!cvar_ || !text || !*text) {
        return;
    }
    void** vtable = *reinterpret_cast<void***>(cvar_);
    if (!vtable || !vtable[25]) {
        return;
    }
    // Verified in CS:GO 1.38.8.1 vstdlib.dll (RVA 0x4BF0, CCvar::ConsoleColorPrintf):
    // variadic virtual method uses __cdecl with explicit `this` and bypasses engine.dll con_filter.
    struct SdkColor {
        std::uint8_t r;
        std::uint8_t g;
        std::uint8_t b;
        std::uint8_t a;
    };
    const SdkColor clr{r, g, b, a};
    using Fn = void(__cdecl*)(void*, const SdkColor&, const char*, ...);
    reinterpret_cast<Fn>(vtable[25])(cvar_, clr, "%s", text);
}

} // namespace primordial::engine
