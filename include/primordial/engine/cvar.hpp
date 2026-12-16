#pragma once

#include <cstdint>

namespace primordial::engine {

class ConVar {
public:
    explicit ConVar(void* raw = nullptr) noexcept : raw_(raw) {}

    [[nodiscard]] bool valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] void* raw() const noexcept { return raw_; }

    [[nodiscard]] float get_float() const noexcept;
    [[nodiscard]] std::int32_t get_int() const noexcept;
    void set_value(const char* value) const noexcept;
    void set_value(float value) const noexcept;
    void set_value(std::int32_t value) const noexcept;

private:
    void* raw_{nullptr};
};

class CvarManager {
public:
    bool initialize() noexcept;

    [[nodiscard]] ConVar find_var(const char* name) const noexcept;
    [[nodiscard]] float get_float(const char* name, float fallback) const noexcept;
    [[nodiscard]] std::int32_t get_int(const char* name, std::int32_t fallback) const noexcept;

    [[nodiscard]] float sv_friction() const noexcept;
    [[nodiscard]] float sv_stopspeed() const noexcept;
    [[nodiscard]] float sv_accelerate() const noexcept;
    [[nodiscard]] float sv_airaccelerate() const noexcept;
    [[nodiscard]] bool sv_accelerate_use_weapon_speed() const noexcept;
    [[nodiscard]] float sv_maxspeed() const noexcept;
    void console_color_printf(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                              std::uint8_t a, const char* text) const noexcept;
    [[nodiscard]] void* raw_interface() const noexcept { return cvar_; }

private:
    void* cvar_{nullptr};
    ConVar var_sv_friction_{};
    ConVar var_sv_stopspeed_{};
    ConVar var_sv_accelerate_{};
    ConVar var_sv_airaccelerate_{};
    ConVar var_sv_accelerate_use_weapon_speed_{};
    ConVar var_sv_maxspeed_{};
};

} // namespace primordial::engine
