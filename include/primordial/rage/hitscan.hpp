#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/lagcomp/lagcomp.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace features::rage::hitscan {

struct lua_context_t {
    std::int32_t target_index{};
    float min_damage{};
    float hitchance{};
    bool safe_point{};
    bool body_lean_safe_point{};
};

} // namespace features::rage::hitscan

namespace primordial::rage::hitscan {

struct HitscanConfig {
    float min_damage{25.0f};
    float autowall_damage{25.0f};
    bool shoot_through_walls{true};
    bool scale_damage_hp{false};

    float hitchance{50.0f};
    bool dynamic_hitchance{false};

    std::array<bool, 6> hitboxes{};        // Head, Chest, Arms, Stomach, Legs, Feet
    std::array<bool, 6> multipoints{};     // Head, Chest, Arms, Stomach, Legs, Feet
    std::array<bool, 6> prefer_hitboxes{}; // Head, Chest, Arms, Stomach, Legs, Feet
    std::array<bool, 6> safe_hitboxes{};   // Head, Chest, Arms, Stomach, Legs, Feet

    float head_multipoint_scale{70.0f};
    float body_multipoint_scale{70.0f};
    bool ignore_limbs_moving{false};

    bool strict_safepoint{false};
    bool force_safepoint{false};
    bool force_body_lean_safepoint{false};
    bool force_lethal{false};
};

struct AimPoint {
    core::Vec3 point{};
    core::Vec3 center{};
    core::Vec3 aim_angles{};
    std::int32_t hitbox{0};
    std::int32_t hitgroup{0};
    std::int32_t hitbox_group_idx{0}; // 0..5
    float damage{0.0f};
    float hitchance{0.0f};
    float safepoint_pct_strict{0.0f};
    float safepoint_pct_normal{0.0f};
    std::int32_t safepoint_branches{0};
    bool body_lean_safe{false};
    bool is_multipoint{false};
    bool is_lethal{false};
    bool is_preferred{false};
    std::int32_t score{0};
    const lagcomp::LagRecord* record{nullptr};
};

// Reconstructs Rage_CountSafepointIntersections (0x401DB320).
[[nodiscard]] std::int32_t count_safepoint_intersections(
    const lagcomp::LagRecord& record, const core::Vec3& eye_pos, const core::Vec3& point,
    std::int32_t hitbox_index, bool* out_body_lean_safe = nullptr) noexcept;

// Generates center + multipoint candidates for a given hitbox index using bone matrix.
void generate_hitbox_points(const sdk::PlayerEntity& player,
                            const animation::BoneMatrixArray& bones,
                            std::int32_t hitbox_index, float head_scale, float body_scale,
                            bool enable_multipoint, bool is_head,
                            std::vector<AimPoint>& out_points) noexcept;

// Reconstructs Rage_ScanTarget (0x401D7E00) + Rage_ScoreAimPoint (0x401D7990) + Rage_RefineEdgeMultipoint (0x401DBA70).
[[nodiscard]] bool scan_record(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                               const void* weapon_info, const engine::NetvarManager& netvars,
                               const core::Vec3& eye_pos, const lagcomp::LagRecord& record,
                               const HitscanConfig& cfg, AimPoint& out_best,
                               bool* out_had_damage_point = nullptr) noexcept;

} // namespace primordial::rage::hitscan
