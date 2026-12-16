#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/lagcomp/lagcomp.hpp"

#include <cstdint>

namespace primordial::rage::hitchance {

struct StudioHitboxInfo {
    std::int32_t bone{0};
    std::int32_t group{0};
    core::Vec3 bbmin{};
    core::Vec3 bbmax{};
    float radius{-1.0f};
};

struct HitchanceResult {
    float hitchance{0.0f};
    float safepoint_pct_strict{0.0f};
    float safepoint_pct_normal{0.0f};
};

// Reads mstudiobbox_t from player's studiohdr_t hitbox set (matches 0x4047E050).
[[nodiscard]] bool get_hitbox_info(const sdk::PlayerEntity& player, std::int32_t hitbox_index,
                                   StudioHitboxInfo& out_info) noexcept;
[[nodiscard]] float get_weapon_inaccuracy(const sdk::WeaponEntity& weapon) noexcept;

// Analytic ray-hitbox intersection (capsule when radius > 0, OBB otherwise).
[[nodiscard]] bool intersect_ray_hitbox(const core::Vec3& ray_start, const core::Vec3& ray_dir,
                                        const core::Matrix3x4& bone_matrix,
                                        const StudioHitboxInfo& hitbox) noexcept;

// Reconstructs Rage_CalcHitchance (0x40184C00): 128-ray spread cone evaluation.
[[nodiscard]] HitchanceResult calc_hitchance(
    const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon, const void* weapon_info,
    const engine::NetvarManager& netvars, const core::Vec3& eye_pos, const core::Vec3& aim_angles,
    const lagcomp::LagRecord& record, std::int32_t hitbox_index,
    float required_hitchance) noexcept;

} // namespace primordial::rage::hitchance
