#pragma once

#include "primordial/lagcomp/lagcomp.hpp"

#include <cstdint>

namespace primordial::resolver {

// Reconstructs Resolver_IsJittering (0x401A3590): checks last 8 records for alternating yaw flips >= 20 deg.
[[nodiscard]] bool is_jittering(const lagcomp::PlayerEntry& entry) noexcept;

// Reconstructs Anim_BuildResolverPoses (0x40199A30): builds 9 pose/bone matrices for safepoint & resolver.
void build_resolver_poses(lagcomp::LagRecord& record, bool include_half_steps,
                          bool include_roll_poses) noexcept;

// Reconstructs Resolver_SelectMatrixAndBodyLean + Resolver_ResolveRecord (0x40199410 + 0x401D7430).
void resolve_record(const lagcomp::PlayerEntry& entry, lagcomp::LagRecord& record) noexcept;

// Tracks fired shots and updates miss counters on shot feedback / player_hurt / bullet_impact (0x401898E0).
void register_fired_shot(std::int32_t player_index, std::int32_t record_index,
                         float sim_time, const core::Vec3& aim_point,
                         std::int32_t hitgroup) noexcept;
void on_bullet_impact(std::int32_t userid, const core::Vec3& impact_pos) noexcept;
void on_player_hurt(std::int32_t victim_userid, std::int32_t attacker_userid,
                    std::int32_t hitgroup, std::int32_t damage) noexcept;
void on_frame_end_check_misses() noexcept;
void reset() noexcept;

} // namespace primordial::resolver
