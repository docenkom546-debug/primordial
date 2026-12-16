#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/cvar.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/trace.hpp"

#include <cstdint>

namespace primordial::rage::autowall {

struct FireBulletResult {
    bool hit{false};
    bool penetrated{false};
    float damage{0.0f};
    std::int32_t hitgroup{0};
    std::int32_t hitbox{0};
    std::int32_t penetration_count{0};
    core::Vec3 end_pos{};
    void* hit_entity{nullptr};
};

void initialize(const engine::NetvarManager& netvars, const engine::CvarManager& cvars,
                const engine::EngineTrace& trace) noexcept;
void shutdown() noexcept;

// Reconstructs Autowall_ScaleDamageByArmor (0x40182950).
[[nodiscard]] float scale_damage_by_armor(const sdk::PlayerEntity& target, float damage,
                                          float armor_ratio, std::int32_t hitgroup,
                                          float headshot_mult, bool is_taser) noexcept;

// Reconstructs Autowall_TraceBullet (0x40182650 / 0x40180EA0 / 0x40181A10).
[[nodiscard]] FireBulletResult trace_bullet(const sdk::PlayerEntity& local,
                                            const sdk::WeaponEntity& weapon,
                                            const void* weapon_info, const core::Vec3& start,
                                            const core::Vec3& end,
                                            const sdk::PlayerEntity& target) noexcept;

// Wall-penetration damage estimate to a dormant enemy world point (no entity hitbox clip).
[[nodiscard]] float trace_bullet_dormant(const sdk::PlayerEntity& local,
                                         const sdk::WeaponEntity& weapon,
                                         const void* weapon_info, const core::Vec3& start,
                                         const core::Vec3& end,
                                         const sdk::PlayerEntity& target,
                                         std::int32_t hitgroup = 2) noexcept;

struct FreestandTraceResult {
    float damage{0.0f};
    core::Vec3 end_pos{};
};

// World-only ballistic penetration trace matching Skeet's FreestandingFilterEngine (0x0600400Bu).
[[nodiscard]] FreestandTraceResult trace_bullet_world(const core::Vec3& start,
                                                      const core::Vec3& end) noexcept;

// Fast visibility check from eye to point against world/target.
[[nodiscard]] bool is_point_visible(const sdk::PlayerEntity& local, const core::Vec3& start,
                                    const core::Vec3& end,
                                    const sdk::PlayerEntity& target) noexcept;

} // namespace primordial::rage::autowall
