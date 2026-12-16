#include "primordial/rage/hitchance.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace primordial::rage::hitchance {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr std::int32_t kSeedCount = 128;

[[nodiscard]] float dot(const core::Vec3& a, const core::Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] core::Vec3 vec_transform(const core::Vec3& in,
                                       const core::Matrix3x4& m) noexcept {
    return {
        in.x * m.m[0][0] + in.y * m.m[0][1] + in.z * m.m[0][2] + m.m[0][3],
        in.x * m.m[1][0] + in.y * m.m[1][1] + in.z * m.m[1][2] + m.m[1][3],
        in.x * m.m[2][0] + in.y * m.m[2][1] + in.z * m.m[2][2] + m.m[2][3],
    };
}

[[nodiscard]] core::Vec3 vec_i_rotate(const core::Vec3& in,
                                      const core::Matrix3x4& m) noexcept {
    return {
        in.x * m.m[0][0] + in.y * m.m[1][0] + in.z * m.m[2][0],
        in.x * m.m[0][1] + in.y * m.m[1][1] + in.z * m.m[2][1],
        in.x * m.m[0][2] + in.y * m.m[1][2] + in.z * m.m[2][2],
    };
}

[[nodiscard]] core::Vec3 vec_i_transform(const core::Vec3& in,
                                         const core::Matrix3x4& m) noexcept {
    const core::Vec3 tmp{in.x - m.m[0][3], in.y - m.m[1][3], in.z - m.m[2][3]};
    return vec_i_rotate(tmp, m);
}

[[nodiscard]] float dist_segment_to_segment_sq(const core::Vec3& p1, const core::Vec3& q1,
                                               const core::Vec3& p2,
                                               const core::Vec3& q2) noexcept {
    const core::Vec3 d1{q1.x - p1.x, q1.y - p1.y, q1.z - p1.z};
    const core::Vec3 d2{q2.x - p2.x, q2.y - p2.y, q2.z - p2.z};
    const core::Vec3 r{p1.x - p2.x, p1.y - p2.y, p1.z - p2.z};

    const float a = dot(d1, d1);
    const float e = dot(d2, d2);
    const float f = dot(d2, r);

    float s = 0.0f;
    float t = 0.0f;
    if (a <= 1e-6f && e <= 1e-6f) {
        return dot(r, r);
    }
    if (a <= 1e-6f) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= 1e-6f) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2);
            const float denom = a * e - b * b;
            s = (denom != 0.0f) ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }

    const core::Vec3 c1{p1.x + d1.x * s, p1.y + d1.y * s, p1.z + d1.z * s};
    const core::Vec3 c2{p2.x + d2.x * t, p2.y + d2.y * t, p2.z + d2.z * t};
    const core::Vec3 diff{c1.x - c2.x, c1.y - c2.y, c1.z - c2.z};
    return dot(diff, diff);
}

[[nodiscard]] bool intersect_ray_obb(const core::Vec3& local_start, const core::Vec3& local_dir,
                                     const core::Vec3& bbmin, const core::Vec3& bbmax) noexcept {
    float tmin = 0.0f;
    float tmax = 1e6f;

    const float s[3] = {local_start.x, local_start.y, local_start.z};
    const float d[3] = {local_dir.x, local_dir.y, local_dir.z};
    const float bmin[3] = {bbmin.x, bbmin.y, bbmin.z};
    const float bmax[3] = {bbmax.x, bbmax.y, bbmax.z};

    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            if (s[i] < bmin[i] || s[i] > bmax[i]) {
                return false;
            }
        } else {
            const float inv = 1.0f / d[i];
            float t1 = (bmin[i] - s[i]) * inv;
            float t2 = (bmax[i] - s[i]) * inv;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) {
                return false;
            }
        }
    }
    return true;
}

void angle_vectors(const core::Vec3& angles, core::Vec3& forward, core::Vec3& right,
                   core::Vec3& up) noexcept {
    const float sp = std::sin(angles.x * kDegToRad);
    const float cp = std::cos(angles.x * kDegToRad);
    const float sy = std::sin(angles.y * kDegToRad);
    const float cy = std::cos(angles.y * kDegToRad);
    const float sr = std::sin(angles.z * kDegToRad);
    const float cr = std::cos(angles.z * kDegToRad);

    forward = {cp * cy, cp * sy, -sp};
    right = {-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp};
    up = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
}

// Deterministic low-discrepancy Halton/golden-angle spread disk matching 0x40184C00 precomputed table.
struct SpreadSample {
    float r_inacc{0.0f};
    float cos_a{1.0f};
    float sin_a{0.0f};
    float r_spread{0.0f};
    float cos_b{1.0f};
    float sin_b{0.0f};
};

const std::array<SpreadSample, kSeedCount>& get_spread_table() noexcept {
    static const auto table = []() noexcept {
        std::array<SpreadSample, kSeedCount> arr{};
        std::uint32_t rng = 0x5A17C0DEu;
        auto next_f = [&rng]() noexcept -> float {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
        };
        for (std::int32_t i = 0; i < kSeedCount; ++i) {
            const float u1 = (static_cast<float>(i) + 0.5f) / static_cast<float>(kSeedCount);
            const float r1 = std::sqrt(u1);
            const float a1 = next_f() * (2.0f * kPi);
            const float r2 = std::sqrt(next_f());
            const float a2 = next_f() * (2.0f * kPi);
            arr[static_cast<std::size_t>(i)] = {
                r1, std::cos(a1), std::sin(a1), r2, std::cos(a2), std::sin(a2),
            };
        }
        return arr;
    }();
    return table;
}

[[nodiscard]] float get_weapon_spread(const sdk::WeaponEntity& weapon) noexcept {
    if (!weapon.valid()) {
        return 0.0f;
    }
    void** vtable = *reinterpret_cast<void***>(weapon.raw());
    if (!vtable || !vtable[453]) {
        return 0.0f;
    }
    using Fn = float(__thiscall*)(void*);
    return reinterpret_cast<Fn>(vtable[453])(weapon.raw());
}

} // namespace

float get_weapon_inaccuracy(const sdk::WeaponEntity& weapon) noexcept {
    if (!weapon.valid()) {
        return 0.0f;
    }
    void** vtable = *reinterpret_cast<void***>(weapon.raw());
    if (!vtable || !vtable[483]) {
        return 0.0f;
    }
    using Fn = float(__thiscall*)(void*);
    return reinterpret_cast<Fn>(vtable[483])(weapon.raw());
}

bool get_hitbox_info(const sdk::PlayerEntity& player, std::int32_t hitbox_index,
                     StudioHitboxInfo& out_info) noexcept {
    out_info = StudioHitboxInfo{};
    if (!player.valid() || hitbox_index < 0 || hitbox_index >= 20) {
        return false;
    }

    // Verified in 0x4047E050 & 0x101D3140: m_pStudioHdr at player + 0x2950 -> *hdr = studiohdr_t*.
    const auto* base = reinterpret_cast<const std::uint8_t*>(player.raw());
    const void* cstudio = *reinterpret_cast<const void* const*>(base + 0x2950);
    if (!cstudio) {
        return false;
    }
    const auto* hdr = *reinterpret_cast<const std::uint8_t* const*>(cstudio);
    if (!hdr) {
        return false;
    }

    const std::int32_t num_hitbox_sets = *reinterpret_cast<const std::int32_t*>(hdr + 172);
    const std::int32_t hitbox_set_idx = *reinterpret_cast<const std::int32_t*>(hdr + 176);
    if (num_hitbox_sets <= 0 || hitbox_set_idx <= 0) {
        return false;
    }

    const std::int32_t set_num = *reinterpret_cast<const std::int32_t*>(base + 0x9FC); // m_nHitboxSet
    const std::int32_t clamped_set = std::clamp(set_num, 0, num_hitbox_sets - 1);
    const auto* set_ptr = hdr + hitbox_set_idx + 12 * clamped_set;
    const std::int32_t num_hitboxes = *reinterpret_cast<const std::int32_t*>(set_ptr + 4);
    const std::int32_t hitbox_idx_off = *reinterpret_cast<const std::int32_t*>(set_ptr + 8);
    if (hitbox_index >= num_hitboxes || hitbox_idx_off <= 0) {
        return false;
    }

    // mstudiobbox_t stride = 68 bytes (verified in 0x4047E050: 68 * a4).
    const auto* bbox = set_ptr + hitbox_idx_off + 68 * hitbox_index;
    out_info.bone = *reinterpret_cast<const std::int32_t*>(bbox + 0);
    out_info.group = *reinterpret_cast<const std::int32_t*>(bbox + 4);
    out_info.bbmin = *reinterpret_cast<const core::Vec3*>(bbox + 8);
    out_info.bbmax = *reinterpret_cast<const core::Vec3*>(bbox + 20);
    out_info.radius = *reinterpret_cast<const float*>(bbox + 60);
    return out_info.bone >= 0 && out_info.bone < 256;
}

bool intersect_ray_hitbox(const core::Vec3& ray_start, const core::Vec3& ray_dir,
                          const core::Matrix3x4& bone_matrix,
                          const StudioHitboxInfo& hitbox) noexcept {
    if (hitbox.radius <= 0.0f) {
        const core::Vec3 local_start = vec_i_transform(ray_start, bone_matrix);
        const core::Vec3 local_dir = vec_i_rotate(ray_dir, bone_matrix);
        return intersect_ray_obb(local_start, local_dir, hitbox.bbmin, hitbox.bbmax);
    }

    const core::Vec3 p1 = vec_transform(hitbox.bbmin, bone_matrix);
    const core::Vec3 q1 = vec_transform(hitbox.bbmax, bone_matrix);
    const core::Vec3 ray_end{
        ray_start.x + ray_dir.x * 8192.0f,
        ray_start.y + ray_dir.y * 8192.0f,
        ray_start.z + ray_dir.z * 8192.0f,
    };
    const float dist_sq = dist_segment_to_segment_sq(p1, q1, ray_start, ray_end);
    return dist_sq <= (hitbox.radius * hitbox.radius);
}

HitchanceResult calc_hitchance(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                               const void* weapon_info, const engine::NetvarManager& netvars,
                               const core::Vec3& eye_pos, const core::Vec3& aim_angles,
                               const lagcomp::LagRecord& record, std::int32_t hitbox_index,
                               float required_hitchance) noexcept {
    HitchanceResult res{};
    if (!local.valid() || !weapon.valid() || !weapon_info || !record.player.valid() ||
        !record.resolved_bones_valid) {
        return res;
    }

    StudioHitboxInfo hitbox{};
    if (!get_hitbox_info(record.player, hitbox_index, hitbox)) {
        return res;
    }

    const auto* winfo = reinterpret_cast<const std::uint8_t*>(weapon_info);
    const float range = *reinterpret_cast<const float*>(winfo + 0x10C);
    const float spread = get_weapon_spread(weapon);
    const float inaccuracy = get_weapon_inaccuracy(weapon);

    // Quick perfect-accuracy check for zero-spread weapons (taser/knife).
    if (spread + inaccuracy <= 1e-5f) {
        core::Vec3 fwd{}, right{}, up{};
        angle_vectors(aim_angles, fwd, right, up);
        if (intersect_ray_hitbox(eye_pos, fwd, record.resolved_bones[static_cast<std::size_t>(hitbox.bone)], hitbox)) {
            res.hitchance = 100.0f;
            res.safepoint_pct_strict = 100.0f;
            res.safepoint_pct_normal = 100.0f;
        }
        return res;
    }

    core::Vec3 fwd{}, right{}, up{};
    angle_vectors(aim_angles, fwd, right, up);

    const auto& table = get_spread_table();
    const bool has_safe_0 = record.resolver_poses[0].valid;
    const bool has_safe_1 = record.resolver_poses[1].valid;
    const bool has_safe_3 = record.resolver_poses[3].valid;

    std::int32_t hits = 0;
    std::int32_t safe_strict_hits = 0;
    std::int32_t safe_normal_hits = 0;

    (void)netvars;
    (void)range;

    for (std::int32_t i = 0; i < kSeedCount; ++i) {
        const auto& s = table[static_cast<std::size_t>(i)];
        const float r_inacc = s.r_inacc * inaccuracy;
        const float r_spread = s.r_spread * spread;
        const float sx = s.cos_a * r_inacc + s.cos_b * r_spread;
        const float sy = s.sin_a * r_inacc + s.sin_b * r_spread;

        core::Vec3 dir{
            fwd.x + right.x * sx + up.x * sy,
            fwd.y + right.y * sx + up.y * sy,
            fwd.z + right.z * sx + up.z * sy,
        };
        const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (len > 1e-6f) {
            dir.x /= len;
            dir.y /= len;
            dir.z /= len;
        }

        const auto bone_idx = static_cast<std::size_t>(hitbox.bone);
        if (intersect_ray_hitbox(eye_pos, dir, record.resolved_bones[bone_idx], hitbox)) {
            ++hits;
            if (has_safe_0 && has_safe_1 && has_safe_3) {
                std::int32_t branches = 0;
                if (intersect_ray_hitbox(eye_pos, dir, record.resolver_poses[0].bones[bone_idx], hitbox)) {
                    ++branches;
                }
                if (intersect_ray_hitbox(eye_pos, dir, record.resolver_poses[1].bones[bone_idx], hitbox)) {
                    ++branches;
                }
                if (intersect_ray_hitbox(eye_pos, dir, record.resolver_poses[3].bones[bone_idx], hitbox)) {
                    ++branches;
                }
                if (branches >= 2) {
                    ++safe_normal_hits;
                }
                if (branches == 3) {
                    ++safe_strict_hits;
                }
            } else {
                ++safe_normal_hits;
                ++safe_strict_hits;
            }
        }
    }

    res.hitchance = (static_cast<float>(hits) / static_cast<float>(kSeedCount)) * 100.0f;
    res.safepoint_pct_normal =
        (static_cast<float>(safe_normal_hits) / static_cast<float>(kSeedCount)) * 100.0f;
    res.safepoint_pct_strict =
        (static_cast<float>(safe_strict_hits) / static_cast<float>(kSeedCount)) * 100.0f;

    if (res.hitchance < required_hitchance) {
        res.hitchance = 0.0f;
    }
    return res;
}

} // namespace primordial::rage::hitchance
