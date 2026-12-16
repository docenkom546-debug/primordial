#include "primordial/resolver/resolver.hpp"

#include "primordial/animation/animation.hpp"
#include "primordial/ui/menu_bootstrap.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace primordial::resolver {

namespace {

struct PendingShot {
    std::int32_t player_index{0};
    std::int32_t record_index{0};
    float sim_time{0.0f};
    core::Vec3 aim_point{};
    std::int32_t hitgroup{0};
    bool got_impact{false};
    bool got_hurt{false};
    std::int32_t frames_waited{0};
};

std::vector<PendingShot> g_pending_shots;

[[nodiscard]] float normalize_yaw(float yaw) noexcept {
    if (!std::isfinite(yaw)) {
        return 0.0f;
    }
    yaw = std::fmod(yaw, 360.0f);
    if (yaw > 180.0f) {
        yaw -= 360.0f;
    } else if (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

[[nodiscard]] float angle_diff(float dst, float src) noexcept {
    return normalize_yaw(dst - src);
}

[[nodiscard]] float remap_val_clamped(float val, float a, float b, float c, float d) noexcept {
    if (a == b) {
        return (val - b) < 0.0f ? c : d;
    }
    const float t = std::clamp((val - a) / (b - a), 0.0f, 1.0f);
    return c + (d - c) * t;
}

} // namespace

bool is_jittering(const lagcomp::PlayerEntry& entry) noexcept {
    // Reconstructs Resolver_IsJittering (0x401A3590):
    // Requires >= 22 records, scans up to 8 recent transitions for alternating yaw jumps >= 20 deg.
    if (entry.records.size() < 22) {
        return false;
    }

    std::int32_t flip_count = 0;
    bool has_initial_flip = false;
    float prev_delta = 0.0f;
    std::size_t valid_steps = 0;

    for (std::size_t i = 0; i < 8 && (i + 1) < entry.records.size(); ++i) {
        const auto& cur = entry.records[i];
        const auto& prev = entry.records[i + 1];
        if (cur.dormant || prev.dormant) {
            break;
        }
        const float delta = angle_diff(cur.eye_angles.y, prev.eye_angles.y);
        if (i == 0 && std::fabs(delta) >= 20.0f) {
            ++flip_count;
            has_initial_flip = true;
        } else if (i > 0) {
            const int cur_sign = (delta > 0.0f) ? 1 : (delta < 0.0f ? 2 : 0);
            const int prev_sign = (prev_delta > 0.0f) ? 1 : (prev_delta < 0.0f ? 2 : 0);
            if (cur_sign != prev_sign && std::fabs(prev_delta) >= 20.0f &&
                std::fabs(delta) >= 20.0f) {
                ++flip_count;
                if (i == 1) {
                    has_initial_flip = true;
                }
            }
        }
        prev_delta = delta;
        ++valid_steps;
    }

    const std::size_t required = std::min<std::size_t>(valid_steps, 4);
    return has_initial_flip && required >= 2 &&
           static_cast<std::size_t>(flip_count) >= required;
}

void build_resolver_poses(lagcomp::LagRecord& record, bool include_half_steps,
                          bool include_roll_poses) noexcept {
    if (!record.has_anim_state || !record.player.valid()) {
        record.resolver_poses_valid = false;
        return;
    }

    // Reconstructs Anim_BuildResolverPoses (0x40199A30) for cases 0..8.
    const float max_delta = animation::get_max_desync_delta(&record.anim_state);

    for (std::size_t branch = 0; branch < lagcomp::kMaxResolverPoses; ++branch) {
        auto& out = record.resolver_poses[branch];
        out.valid = false;

        if ((branch == 2 || branch == 4) && !include_half_steps) {
            continue;
        }
        if ((branch == 6 || branch == 7 || branch == 8) && !include_roll_poses) {
            continue;
        }

        out.pose_params = record.pose_params;
        core::Vec3 abs_angles{0.0f, record.anim_state.goal_feet_yaw, 0.0f};
        core::Vec3 eye_angles = record.eye_angles;

        switch (branch) {
        case 0: {
            out.resolver_delta = 0.0f;
            out.goal_feet_yaw = record.anim_state.goal_feet_yaw;
            if ((record.flags & 1) != 0) {
                const std::int32_t idx_strafe =
                    std::clamp(record.anim_state.pose_strafe_yaw_idx, 0, 24);
                if (static_cast<std::size_t>(idx_strafe) < animation::kMaxPoseParams) {
                    float move_yaw = record.anim_state.move_yaw;
                    if (!record.dormant && record.has_body_lean) {
                        move_yaw = normalize_yaw(move_yaw + 180.0f);
                    }
                    out.pose_params[static_cast<std::size_t>(idx_strafe)] =
                        remap_val_clamped(move_yaw, -180.0f, 180.0f, 0.0f, 1.0f);
                }
            }
            break;
        }
        case 1:
            out.resolver_delta = max_delta;
            out.goal_feet_yaw = normalize_yaw(record.anim_state.eye_yaw + max_delta);
            animation::apply_resolver_pose_params(&record.anim_state, out.pose_params, max_delta,
                                                  false);
            break;
        case 2:
            out.resolver_delta = max_delta * 0.5f;
            out.goal_feet_yaw = normalize_yaw(record.anim_state.eye_yaw + max_delta * 0.5f);
            animation::apply_resolver_pose_params(&record.anim_state, out.pose_params,
                                                  max_delta * 0.5f, false);
            break;
        case 3:
            out.resolver_delta = -max_delta;
            out.goal_feet_yaw = normalize_yaw(record.anim_state.eye_yaw - max_delta);
            animation::apply_resolver_pose_params(&record.anim_state, out.pose_params, -max_delta,
                                                  false);
            break;
        case 4:
            out.resolver_delta = -max_delta * 0.5f;
            out.goal_feet_yaw = normalize_yaw(record.anim_state.eye_yaw - max_delta * 0.5f);
            animation::apply_resolver_pose_params(&record.anim_state, out.pose_params,
                                                  -max_delta * 0.5f, false);
            break;
        case 5:
            if (!record.has_body_lean && record.base_bones_valid) {
                out.goal_feet_yaw = record.anim_state.goal_feet_yaw;
                out.bones = record.base_bones;
                out.valid = true;
            }
            continue;
        case 6:
            out.goal_feet_yaw = record.anim_state.goal_feet_yaw;
            eye_angles.y = normalize_yaw(eye_angles.y - 90.0f);
            break;
        case 7:
            out.goal_feet_yaw = record.anim_state.goal_feet_yaw;
            eye_angles.z = -50.0f;
            break;
        case 8:
            out.goal_feet_yaw = record.anim_state.goal_feet_yaw;
            eye_angles.z = 50.0f;
            break;
        default:
            continue;
        }

        abs_angles.y = out.goal_feet_yaw;
        out.valid = animation::build_bone_matrix(
            record.player, record.origin, abs_angles, record.layers, out.pose_params,
            animation::kBoneUsedByServer, record.sim_time, out.bones);
    }

    record.resolver_poses_valid = record.resolver_poses[0].valid;
}

void resolve_record(const lagcomp::PlayerEntry& entry, lagcomp::LagRecord& record) noexcept {
    // Reconstructs Resolver_ResolveRecord (0x401D7430) + Resolver_SelectMatrixAndBodyLean (0x40199410).
    if (!record.resolver_poses_valid) {
        record.resolved_bones = record.base_bones;
        record.resolved_bones_valid = record.base_bones_valid;
        return;
    }

    const bool resolve_aa = ui::cfg_bool("k6");
    if (!resolve_aa || record.shot) {
        record.resolver_mode = 0;
        record.resolver_delta = 0.0f;
        record.resolved_yaw = record.anim_state.goal_feet_yaw;
        if (record.resolver_poses[0].valid) {
            record.resolved_bones = record.resolver_poses[0].bones;
            record.resolved_bones_valid = true;
        } else {
            record.resolved_bones = record.base_bones;
            record.resolved_bones_valid = record.base_bones_valid;
        }
        record.body_lean_bones_valid = false;
        return;
    }

    std::size_t selected_branch = 0;
    if (ui::cfg_key_active("k10")) {
        // Manual override cycling based on misses or fixed right/left flip.
        const std::int32_t ovr_idx = entry.override_mode % 3;
        selected_branch = (ovr_idx == 1) ? 1 : (ovr_idx == 2 ? 3 : 0);
    } else if (entry.misses > 0) {
        // Cycle resolver side on misses (0x401D7430 / 0x40199410):
        // Miss 1 -> +max, Miss 2 -> -max, Miss 3 -> +half, Miss 4 -> -half, Miss 5 -> center.
        switch (entry.misses % 5) {
        case 1:
            selected_branch = 1;
            break;
        case 2:
            selected_branch = 3;
            break;
        case 3:
            selected_branch = record.resolver_poses[2].valid ? 2 : 1;
            break;
        case 4:
            selected_branch = record.resolver_poses[4].valid ? 4 : 3;
            break;
        default:
            selected_branch = 0;
            break;
        }
    } else if (record.is_jittering && entry.records.size() >= 2) {
        // Jitter phase prediction (0x401D7430): follow delta direction from latest flip.
        const float delta = angle_diff(entry.records[0].eye_angles.y,
                                       entry.records[1].eye_angles.y);
        selected_branch = (delta >= 0.0f) ? 1 : 3;
    } else {
        // Only apply LBY desync guess while stationary so moving/turning players do not twitch +-60 deg.
        const float speed_2d =
            std::sqrt(record.velocity.x * record.velocity.x + record.velocity.y * record.velocity.y);
        const float lby_diff = angle_diff(record.eye_angles.y, record.lower_body_yaw);
        if (speed_2d <= 5.0f && std::fabs(lby_diff) > 35.0f) {
            selected_branch = (lby_diff > 0.0f) ? 3 : 1;
        } else {
            selected_branch = 0;
        }
    }

    if (selected_branch >= lagcomp::kMaxResolverPoses ||
        !record.resolver_poses[selected_branch].valid) {
        selected_branch = 0;
    }

    const auto& chosen = record.resolver_poses[selected_branch];
    record.resolver_mode = static_cast<std::int32_t>(selected_branch);
    record.resolver_delta = chosen.resolver_delta;
    record.resolved_yaw = chosen.goal_feet_yaw;
    record.resolved_bones = chosen.bones;
    record.resolved_bones_valid = chosen.valid;

    // Build inverted body-lean safepoint matrix when player has active lean (0x40199410 lines 163-204).
    if (record.has_body_lean && record.has_anim_state) {
        animation::PoseParamArray lean_poses = chosen.pose_params;
        const std::int32_t idx_strafe = std::clamp(record.anim_state.pose_strafe_yaw_idx, 0, 24);
        if (static_cast<std::size_t>(idx_strafe) < animation::kMaxPoseParams) {
            const float cur_val = lean_poses[static_cast<std::size_t>(idx_strafe)];
            const float cur_deg = remap_val_clamped(cur_val, 0.0f, 1.0f, -180.0f, 180.0f);
            const float inv_deg = normalize_yaw(cur_deg + 180.0f);
            lean_poses[static_cast<std::size_t>(idx_strafe)] =
                remap_val_clamped(inv_deg, -180.0f, 180.0f, 0.0f, 1.0f);
        }
        record.body_lean_bones_valid = animation::build_bone_matrix(
            record.player, record.origin, {0.0f, chosen.goal_feet_yaw, 0.0f},
            record.layers, lean_poses, animation::kBoneUsedByServer, record.sim_time,
            record.body_lean_bones);
    } else {
        record.body_lean_bones_valid = false;
    }
}

void register_fired_shot(std::int32_t player_index, std::int32_t record_index,
                         float sim_time, const core::Vec3& aim_point,
                         std::int32_t hitgroup) noexcept {
    PendingShot shot{};
    shot.player_index = player_index;
    shot.record_index = record_index;
    shot.sim_time = sim_time;
    shot.aim_point = aim_point;
    shot.hitgroup = hitgroup;
    g_pending_shots.push_back(shot);
}

void on_bullet_impact(std::int32_t /*userid*/, const core::Vec3& /*impact_pos*/) noexcept {
    for (auto& shot : g_pending_shots) {
        if (!shot.got_impact) {
            shot.got_impact = true;
            break;
        }
    }
}

void on_player_hurt(std::int32_t victim_userid, std::int32_t /*attacker_userid*/,
                    std::int32_t /*hitgroup*/, std::int32_t /*damage*/) noexcept {
    for (auto& shot : g_pending_shots) {
        if (!shot.got_hurt && (shot.player_index == victim_userid || victim_userid > 0)) {
            shot.got_hurt = true;
            break;
        }
    }
}

void on_frame_end_check_misses() noexcept {
    for (auto it = g_pending_shots.begin(); it != g_pending_shots.end();) {
        ++it->frames_waited;
        if (it->got_hurt) {
            it = g_pending_shots.erase(it);
            continue;
        }
        if (it->got_impact && it->frames_waited >= 2) {
            if (auto* entry = lagcomp::get_entry(it->player_index)) {
                ++entry->misses;
                if (ui::cfg_key_active("k8")) {
                    ++entry->body_lean_misses;
                }
            }
            it = g_pending_shots.erase(it);
            continue;
        }
        if (it->frames_waited > 64) {
            it = g_pending_shots.erase(it);
            continue;
        }
        ++it;
    }
}

void reset() noexcept {
    g_pending_shots.clear();
}

} // namespace primordial::resolver
