#include "primordial/rage/hitscan.hpp"

#include "primordial/rage/autowall.hpp"
#include "primordial/rage/hitchance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace primordial::rage::hitscan {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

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

[[nodiscard]] core::Vec3 calc_angle(const core::Vec3& src, const core::Vec3& dst) noexcept {
    const float dx = dst.x - src.x;
    const float dy = dst.y - src.y;
    const float dz = dst.z - src.z;
    const float hyp = std::sqrt(dx * dx + dy * dy);
    if (hyp < 1e-4f) {
        return {};
    }
    return {
        std::clamp(std::atan2(-dz, hyp) * kRadToDeg, -89.0f, 89.0f),
        normalize_yaw(std::atan2(dy, dx) * kRadToDeg),
        0.0f,
    };
}

[[nodiscard]] core::Vec3 vec_transform(const core::Vec3& in,
                                       const core::Matrix3x4& m) noexcept {
    return {
        in.x * m.m[0][0] + in.y * m.m[0][1] + in.z * m.m[0][2] + m.m[0][3],
        in.x * m.m[1][0] + in.y * m.m[1][1] + in.z * m.m[1][2] + m.m[1][3],
        in.x * m.m[2][0] + in.y * m.m[2][1] + in.z * m.m[2][2] + m.m[2][3],
    };
}

[[nodiscard]] core::Vec3 vec_normalize(const core::Vec3& v) noexcept {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-6f) {
        return {};
    }
    return {v.x / len, v.y / len, v.z / len};
}

[[nodiscard]] std::int32_t hitbox_to_group_idx(std::int32_t hb) noexcept {
    switch (hb) {
    case 0: // HEAD
        return 0;
    case 4:
    case 5:
    case 6: // CHEST
        return 1;
    case 13:
    case 14:
    case 15:
    case 16: // ARMS
        return 2;
    case 2:
    case 3: // PELVIS, STOMACH
        return 3;
    case 7:
    case 8:
    case 9:
    case 10: // THIGHS, CALVES
        return 4;
    case 11:
    case 12: // FEET
        return 5;
    default:
        return 3;
    }
}

[[nodiscard]] bool is_limb_hitbox(std::int32_t hb) noexcept {
    const std::int32_t grp = hitbox_to_group_idx(hb);
    return grp == 2 || grp == 4 || grp == 5;
}

void score_aim_point(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                     const void* weapon_info, const engine::NetvarManager& netvars,
                     const core::Vec3& eye_pos, const lagcomp::LagRecord& record,
                     const HitscanConfig& cfg, float target_hp, AimPoint& pt) noexcept {
    // Reconstructs Rage_ScoreAimPoint (0x401D7990).
    pt.aim_angles = calc_angle(eye_pos, pt.point);
    const auto hc_res = hitchance::calc_hitchance(local, weapon, weapon_info, netvars, eye_pos,
                                                  pt.aim_angles, record, pt.hitbox,
                                                  cfg.hitchance);
    pt.hitchance = hc_res.hitchance;
    pt.safepoint_pct_strict = hc_res.safepoint_pct_strict;
    pt.safepoint_pct_normal = hc_res.safepoint_pct_normal;

    if (pt.hitchance <= 0.0f) {
        pt.score = -100000;
        return;
    }

    const float chosen_sp =
        cfg.strict_safepoint ? pt.safepoint_pct_strict : pt.safepoint_pct_normal;
    if ((cfg.force_safepoint || cfg.safe_hitboxes[static_cast<std::size_t>(pt.hitbox_group_idx)]) &&
        chosen_sp <= 0.0f) {
        pt.score = -100000;
        return;
    }

    const float req_dmg = cfg.scale_damage_hp
                              ? std::min(cfg.min_damage, target_hp + 2.0f)
                              : cfg.min_damage;
    const float dmg_ratio = std::clamp(pt.damage / std::max(req_dmg, 1.0f), 0.0f, 2.5f);

    std::int32_t s = static_cast<std::int32_t>(
        pt.hitchance * 0.7f + pt.safepoint_pct_normal * 0.4f +
        (pt.safepoint_pct_strict - pt.safepoint_pct_normal) * 0.2f + dmg_ratio * 100.0f);

    s += pt.safepoint_branches * 18;
    if (pt.body_lean_safe) {
        s += 12;
    }
    if (pt.is_preferred) {
        s += 45;
    }
    if (!pt.is_multipoint) {
        s += 25;
    }
    pt.is_lethal = (pt.damage >= target_hp);
    if (pt.is_lethal && pt.hitbox_group_idx != 0) {
        s += 100;
    } else if (pt.is_lethal) {
        s += 40;
    }

    pt.score = s;
}

} // namespace

std::int32_t count_safepoint_intersections(const lagcomp::LagRecord& record,
                                           const core::Vec3& eye_pos, const core::Vec3& point,
                                           std::int32_t hitbox_index,
                                           bool* out_body_lean_safe) noexcept {
    if (out_body_lean_safe) {
        *out_body_lean_safe = false;
    }
    if (!record.player.valid() || !record.resolver_poses_valid) {
        return 0;
    }

    // Reconstructs Rage_CountSafepointIntersections (0x401DB320).
    hitchance::StudioHitboxInfo hitbox{};
    if (!hitchance::get_hitbox_info(record.player, hitbox_index, hitbox)) {
        return 0;
    }

    const core::Vec3 dir = vec_normalize({
        point.x - eye_pos.x,
        point.y - eye_pos.y,
        point.z - eye_pos.z,
    });
    const auto bone_idx = static_cast<std::size_t>(hitbox.bone);

    const bool hit_0 = record.resolver_poses[0].valid &&
                       hitchance::intersect_ray_hitbox(
                           eye_pos, dir, record.resolver_poses[0].bones[bone_idx], hitbox);
    const bool hit_1 = record.resolver_poses[1].valid &&
                       hitchance::intersect_ray_hitbox(
                           eye_pos, dir, record.resolver_poses[1].bones[bone_idx], hitbox);
    const bool hit_3 = record.resolver_poses[3].valid &&
                       hitchance::intersect_ray_hitbox(
                           eye_pos, dir, record.resolver_poses[3].bones[bone_idx], hitbox);

    std::int32_t count = (hit_0 ? 1 : 0) + (hit_1 ? 1 : 0) + (hit_3 ? 1 : 0);

    if (out_body_lean_safe) {
        if (!record.has_body_lean || !record.body_lean_bones_valid) {
            *out_body_lean_safe = true;
        } else {
            *out_body_lean_safe = hitchance::intersect_ray_hitbox(
                eye_pos, dir, record.body_lean_bones[bone_idx], hitbox);
        }
    }

    return count;
}

void generate_hitbox_points(const sdk::PlayerEntity& player,
                            const animation::BoneMatrixArray& bones,
                            std::int32_t hitbox_index, float head_scale, float body_scale,
                            bool enable_multipoint, bool is_head,
                            std::vector<AimPoint>& out_points) noexcept {
    hitchance::StudioHitboxInfo hb{};
    if (!hitchance::get_hitbox_info(player, hitbox_index, hb)) {
        return;
    }

    const auto& bone = bones[static_cast<std::size_t>(hb.bone)];
    const core::Vec3 min_w = vec_transform(hb.bbmin, bone);
    const core::Vec3 max_w = vec_transform(hb.bbmax, bone);
    const core::Vec3 center{
        (min_w.x + max_w.x) * 0.5f,
        (min_w.y + max_w.y) * 0.5f,
        (min_w.z + max_w.z) * 0.5f,
    };

    const std::int32_t grp = hitbox_to_group_idx(hitbox_index);
    AimPoint center_pt{};
    center_pt.point = center;
    center_pt.center = center;
    center_pt.hitbox = hitbox_index;
    center_pt.hitgroup = hb.group;
    center_pt.hitbox_group_idx = grp;
    center_pt.is_multipoint = false;
    out_points.push_back(center_pt);

    if (!enable_multipoint) {
        return;
    }

    const float scale_pct = std::clamp(is_head ? head_scale : body_scale, 0.0f, 100.0f) * 0.01f;
    if (scale_pct <= 0.05f || hb.radius <= 0.0f) {
        return;
    }

    const float r = hb.radius * scale_pct;
    // Orthogonal basis from capsule axis / local bone axes.
    const core::Vec3 right{bone.m[0][1], bone.m[1][1], bone.m[2][1]};
    const core::Vec3 up{bone.m[0][2], bone.m[1][2], bone.m[2][2]};

    auto push_offset = [&](const core::Vec3& p) noexcept {
        AimPoint mp{};
        mp.point = p;
        mp.center = center;
        mp.hitbox = hitbox_index;
        mp.hitgroup = hb.group;
        mp.hitbox_group_idx = grp;
        mp.is_multipoint = true;
        out_points.push_back(mp);
    };

    if (is_head) {
        // Top, left, right, back-left, back-right head multipoints.
        push_offset({center.x, center.y, center.z + r});
        push_offset({center.x + right.x * r, center.y + right.y * r, center.z + right.z * r});
        push_offset({center.x - right.x * r, center.y - right.y * r, center.z - right.z * r});
        push_offset({center.x + up.x * r * 0.7f, center.y + up.y * r * 0.7f,
                     center.z + up.z * r * 0.7f});
    } else {
        push_offset({center.x + right.x * r, center.y + right.y * r, center.z + right.z * r});
        push_offset({center.x - right.x * r, center.y - right.y * r, center.z - right.z * r});
    }
}

bool scan_record(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                 const void* weapon_info, const engine::NetvarManager& netvars,
                 const core::Vec3& eye_pos, const lagcomp::LagRecord& record,
                 const HitscanConfig& cfg, AimPoint& out_best,
                 bool* out_had_damage_point) noexcept {
    if (out_had_damage_point) {
        *out_had_damage_point = false;
    }
    if (!local.valid() || !weapon.valid() || !weapon_info || !record.player.valid() ||
        !record.resolved_bones_valid) {
        return false;
    }

    const float target_hp = static_cast<float>(std::max(1, record.player.health(netvars)));
    const float speed_2d =
        std::sqrt(record.velocity.x * record.velocity.x + record.velocity.y * record.velocity.y);
    const bool enemy_moving = speed_2d > 5.0f;

    // Ordered hitbox scan priority (Head, Stomach/Pelvis, Chest, Arms, Legs, Feet).
    static constexpr std::array<std::int32_t, 16> kScanHitboxes = {
        0,       // Head
        3, 2,    // Stomach, Pelvis
        6, 5, 4, // Chest
        13, 14, 15, 16, // Arms
        7, 8, 9, 10,    // Legs
        11, 12,         // Feet
    };

    std::vector<AimPoint> candidates;
    candidates.reserve(48);

    for (const std::int32_t hb : kScanHitboxes) {
        const std::int32_t grp = hitbox_to_group_idx(hb);
        const auto grp_u = static_cast<std::size_t>(grp);
        if (!cfg.hitboxes[grp_u]) {
            continue;
        }
        if (cfg.ignore_limbs_moving && enemy_moving && is_limb_hitbox(hb)) {
            continue;
        }

        const bool is_head = (hb == 0);
        const std::size_t prev_sz = candidates.size();
        generate_hitbox_points(record.player, record.resolved_bones, hb, cfg.head_multipoint_scale,
                               cfg.body_multipoint_scale, cfg.multipoints[grp_u], is_head,
                               candidates);
        for (std::size_t i = prev_sz; i < candidates.size(); ++i) {
            candidates[i].is_preferred = cfg.prefer_hitboxes[grp_u];
            candidates[i].record = &record;
        }
    }

    if (candidates.empty()) {
        return false;
    }

    // Apply target's lagrecord bone cache & bounds before tracing autowall.
    lagcomp::PlayerBackup backup{};
    lagcomp::backup_player(record.player, backup);
    lagcomp::apply_record(record, true);

    std::vector<AimPoint> valid_points;
    valid_points.reserve(candidates.size());

    const float base_req =
        cfg.force_lethal
            ? target_hp
            : (cfg.scale_damage_hp ? std::min(cfg.min_damage, target_hp + 2.0f) : cfg.min_damage);

    for (auto& pt : candidates) {
        bool lean_safe = false;
        pt.safepoint_branches = count_safepoint_intersections(record, eye_pos, pt.point,
                                                              pt.hitbox, &lean_safe);
        pt.body_lean_safe = lean_safe;

        const std::int32_t min_branches = cfg.strict_safepoint ? 3 : 2;
        if ((cfg.force_safepoint || cfg.safe_hitboxes[static_cast<std::size_t>(pt.hitbox_group_idx)]) &&
            pt.safepoint_branches < min_branches) {
            continue;
        }
        if (cfg.force_body_lean_safepoint && !pt.body_lean_safe) {
            continue;
        }

        if (!cfg.shoot_through_walls) {
            if (!autowall::is_point_visible(local, eye_pos, pt.point, record.player)) {
                continue;
            }
        }

        const auto fb =
            autowall::trace_bullet(local, weapon, weapon_info, eye_pos, pt.point, record.player);
        if (!fb.hit || fb.damage < 1.0f) {
            continue;
        }

        const float min_req = fb.penetrated ? std::max(base_req, cfg.autowall_damage) : base_req;
        if (fb.damage < min_req) {
            continue;
        }

        pt.damage = fb.damage;
        pt.hitgroup = fb.hitgroup;
        valid_points.push_back(pt);
    }

    lagcomp::restore_player(backup);

    if (valid_points.empty()) {
        return false;
    }
    if (out_had_damage_point) {
        *out_had_damage_point = true;
    }

    // Pre-sort by raw damage + preference + safepoint count, then run full 128-ray hitchance on top 4 (0x401D7E00).
    std::sort(valid_points.begin(), valid_points.end(),
              [](const AimPoint& a, const AimPoint& b) noexcept {
                  if (a.is_preferred != b.is_preferred) {
                      return a.is_preferred > b.is_preferred;
                  }
                  if (a.safepoint_branches != b.safepoint_branches) {
                      return a.safepoint_branches > b.safepoint_branches;
                  }
                  return a.damage > b.damage;
              });

    bool found = false;
    const std::size_t eval_limit = std::min<std::size_t>(valid_points.size(), 4);
    for (std::size_t i = 0; i < eval_limit; ++i) {
        auto& pt = valid_points[i];
        score_aim_point(local, weapon, weapon_info, netvars, eye_pos, record, cfg, target_hp, pt);
        if (pt.hitchance <= 0.0f || pt.score <= -50000) {
            continue;
        }
        if (!found || pt.score > out_best.score) {
            out_best = pt;
            found = true;
        }
    }

    return found;
}

} // namespace primordial::rage::hitscan
