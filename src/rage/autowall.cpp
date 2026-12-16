#include "primordial/rage/autowall.hpp"

#include "primordial/engine/interfaces.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace primordial::rage::autowall {

namespace {

constexpr std::uint32_t kMaskShotHull = 0x4600400Bu;      // MASK_SHOT_HULL
constexpr std::uint32_t kMaskFreestanding = 0x0600400Bu;  // Skeet FreestandingFilterEngine mask
constexpr std::uint32_t kMaskShot = 0x46004003u;          // MASK_SHOT
constexpr std::int32_t kHitgroupGear = 10;
constexpr std::int16_t kItemTaser = 31;

class TraceFilterRejectAll final : public engine::ITraceFilter {
public:
    bool should_hit_entity(void* /*entity*/, std::int32_t /*contents_mask*/) override {
        return false;
    }
    std::int32_t get_trace_type() const override { return 0; } // TRACE_EVERYTHING
};

// CS:GO surfacedata_t offsets verified in 0x40181A10:
// +0x58 (88) = flPenetrationModifier, +0x60 (96) = unsigned short material.
struct SurfaceDataView {
    float penetration_modifier{1.0f};
    std::uint16_t material{0};
};

const engine::NetvarManager* g_netvars = nullptr;
const engine::CvarManager* g_cvars = nullptr;
const engine::EngineTrace* g_trace = nullptr;
void* g_physics_surface_props = nullptr;

[[nodiscard]] SurfaceDataView get_surface_data(std::int16_t surface_props) noexcept {
    SurfaceDataView out{};
    if (!g_physics_surface_props) {
        return out;
    }
    void** vtable = *reinterpret_cast<void***>(g_physics_surface_props);
    if (!vtable || !vtable[5]) {
        return out;
    }
    using Fn = const void*(__thiscall*)(void*, std::int32_t);
    const void* data = reinterpret_cast<Fn>(vtable[5])(g_physics_surface_props, surface_props);
    if (!data) {
        return out;
    }
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(data);
    out.penetration_modifier = *reinterpret_cast<const float*>(bytes + 88);
    out.material = *reinterpret_cast<const std::uint16_t*>(bytes + 96);
    return out;
}

[[nodiscard]] bool is_breakable_entity(void* entity) noexcept {
    if (!entity || !g_netvars) {
        return false;
    }
    // Check CBreakableSurface / CBaseDoor / takeDamage == DAMAGE_YES (+0x280).
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(entity);
    const std::uint8_t take_damage = *(bytes + 0x280);
    if (take_damage == 2) {
        return true;
    }
    return false;
}

[[nodiscard]] float vec_length(const core::Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

[[nodiscard]] core::Vec3 vec_normalize(const core::Vec3& v) noexcept {
    const float len = vec_length(v);
    if (len < 1e-6f) {
        return {};
    }
    return {v.x / len, v.y / len, v.z / len};
}

void clip_trace_to_player(const core::Vec3& start, const core::Vec3& end, std::uint32_t mask,
                          const sdk::PlayerEntity& player,
                          engine::GameTrace& trace) noexcept {
    // Reconstructs Autowall_ClipTraceToPlayers (0x40180D80).
    if (!g_trace || !player.valid() || player.dormant()) {
        return;
    }
    engine::Ray_t ray{};
    ray.init(start, end);
    engine::GameTrace player_trace{};
    g_trace->clip_ray_to_entity(ray, mask, player.raw(), player_trace);
    if (player_trace.fraction < trace.fraction) {
        trace = player_trace;
    }
}

bool trace_to_exit(const core::Vec3& start, const core::Vec3& dir, core::Vec3& out_end,
                   const engine::GameTrace& enter_trace, engine::GameTrace& exit_trace,
                   void* skip_entity, engine::ITraceFilter* custom_filter = nullptr,
                   std::uint32_t trace_mask = kMaskShotHull) noexcept {
    // Reconstructs sub_40182BB0 inside 0x40181A10: 90-unit step-out trace (step = 4.0).
    float dist = 0.0f;
    std::int32_t first_contents = 0;

    while (dist <= 90.0f) {
        dist += 4.0f;
        out_end = {
            start.x + dir.x * dist,
            start.y + dir.y * dist,
            start.z + dir.z * dist,
        };

        const std::int32_t point_contents =
            g_trace->get_point_contents(out_end, trace_mask);
        if (first_contents == 0) {
            first_contents = point_contents;
        }

        if ((point_contents & trace_mask) == 0 ||
            ((point_contents & 0x40000000) != 0 && point_contents != first_contents)) {
            const core::Vec3 prev{
                out_end.x - dir.x * 4.0f,
                out_end.y - dir.y * 4.0f,
                out_end.z - dir.z * 4.0f,
            };

            engine::Ray_t ray{};
            ray.init(out_end, prev);
            engine::TraceFilterSimple default_filter{skip_entity};
            engine::ITraceFilter* active_filter = custom_filter ? custom_filter : &default_filter;
            g_trace->trace_ray(ray, trace_mask, active_filter, exit_trace);

            if (exit_trace.start_solid && (exit_trace.surface.flags & 0x8000u) != 0) {
                engine::TraceFilterSimple filter_hit{exit_trace.hit_entity};
                engine::ITraceFilter* hit_filter = custom_filter ? custom_filter : &filter_hit;
                engine::Ray_t ray2{};
                ray2.init(out_end, start);
                g_trace->trace_ray(ray2, trace_mask, hit_filter, exit_trace);
                if (exit_trace.fraction < 1.0f && !exit_trace.start_solid) {
                    out_end = exit_trace.end_pos;
                    return true;
                }
                continue;
            }

            if (exit_trace.fraction < 1.0f && !exit_trace.start_solid) {
                const bool enter_nodraw = (enter_trace.surface.flags & 0x0080u) != 0;
                const bool exit_nodraw = (exit_trace.surface.flags & 0x0080u) != 0;
                if (exit_nodraw && is_breakable_entity(enter_trace.hit_entity) &&
                    is_breakable_entity(exit_trace.hit_entity)) {
                    out_end = exit_trace.end_pos;
                    return true;
                }
                if (!exit_nodraw || enter_nodraw) {
                    const float dot =
                        exit_trace.plane.normal.x * dir.x + exit_trace.plane.normal.y * dir.y +
                        exit_trace.plane.normal.z * dir.z;
                    if (dot <= 1.0f) {
                        const float back = exit_trace.fraction * 4.0f;
                        out_end.x -= dir.x * back;
                        out_end.y -= dir.y * back;
                        out_end.z -= dir.z * back;
                        return true;
                    }
                }
                continue;
            }

            if (enter_trace.hit_entity != nullptr && enter_trace.hit_entity != skip_entity &&
                is_breakable_entity(enter_trace.hit_entity)) {
                exit_trace = enter_trace;
                exit_trace.end_pos = {
                    start.x + dir.x,
                    start.y + dir.y,
                    start.z + dir.z,
                };
                return true;
            }
        }
    }
    return false;
}

bool handle_bullet_penetration(float penetration_power,
                               const engine::GameTrace& enter_trace, core::Vec3& eye_pos,
                               const core::Vec3& dir, std::int32_t& hits_left,
                               float& current_damage, void* skip_entity,
                               engine::ITraceFilter* custom_filter = nullptr,
                               std::uint32_t trace_mask = kMaskShotHull) noexcept {
    // Reconstructs sub_40181A10 (HandleBulletPenetration).
    if (penetration_power <= 0.0f) {
        return false;
    }

    const SurfaceDataView enter_surf = get_surface_data(enter_trace.surface.surface_props);
    const bool is_grate = (enter_trace.contents & 0x0008) != 0;
    const bool is_nodraw = (enter_trace.surface.flags & 0x0080u) != 0;

    if (hits_left <= 0 && !is_nodraw && !is_grate && enter_surf.material != 'G' &&
        enter_surf.material != 'Y') {
        return false;
    }

    core::Vec3 exit_end{};
    engine::GameTrace exit_trace{};
    if (!trace_to_exit(enter_trace.end_pos, dir, exit_end, enter_trace, exit_trace, skip_entity,
                       custom_filter, trace_mask)) {
        if ((g_trace->get_point_contents(enter_trace.end_pos, 0x600400Bu) & 0x600400Bu) == 0) {
            return false;
        }
    }

    const SurfaceDataView exit_surf = get_surface_data(exit_trace.surface.surface_props);
    float damage_mod = 0.16f;
    float combined_pen_mod = 0.0f;

    if (enter_surf.material == 'G' || enter_surf.material == 'Y') {
        combined_pen_mod = 3.0f;
        damage_mod = 0.05f;
    } else if (is_grate || is_nodraw) {
        combined_pen_mod = 1.0f;
        damage_mod = 0.16f;
    } else {
        combined_pen_mod = (enter_surf.penetration_modifier + exit_surf.penetration_modifier) * 0.5f;
        damage_mod = 0.16f;
    }

    if (enter_surf.material == exit_surf.material) {
        if (exit_surf.material == 'W' || exit_surf.material == 'U') {
            combined_pen_mod = 3.0f;
        } else if (exit_surf.material == 'L') {
            combined_pen_mod = 2.0f;
        }
    }

    const float thickness_sq =
        (exit_trace.end_pos.x - enter_trace.end_pos.x) *
            (exit_trace.end_pos.x - enter_trace.end_pos.x) +
        (exit_trace.end_pos.y - enter_trace.end_pos.y) *
            (exit_trace.end_pos.y - enter_trace.end_pos.y) +
        (exit_trace.end_pos.z - enter_trace.end_pos.z) *
            (exit_trace.end_pos.z - enter_trace.end_pos.z);

    const float inv_pen_mod = 1.0f / std::max(combined_pen_mod, 0.01f);
    const float pen_wep_mod = (3.0f / penetration_power) * 1.25f;
    const float lost_damage =
        ((inv_pen_mod * 3.0f) * pen_wep_mod) + (damage_mod * current_damage) +
        ((inv_pen_mod * thickness_sq) / 24.0f);

    const float clamped_loss = std::max(0.0f, lost_damage);
    if (clamped_loss > current_damage) {
        return false;
    }

    current_damage -= clamped_loss;
    if (current_damage < 1.0f) {
        return false;
    }

    eye_pos = exit_trace.end_pos;
    --hits_left;
    return true;
}

} // namespace

void initialize(const engine::NetvarManager& netvars, const engine::CvarManager& cvars,
                const engine::EngineTrace& trace) noexcept {
    g_netvars = &netvars;
    g_cvars = &cvars;
    g_trace = &trace;
    g_physics_surface_props = engine::get_interface("vphysics.dll", "VPhysicsSurfaceProps001");
}

void shutdown() noexcept {
    g_netvars = nullptr;
    g_cvars = nullptr;
    g_trace = nullptr;
    g_physics_surface_props = nullptr;
}

float scale_damage_by_armor(const sdk::PlayerEntity& target, float damage,
                            float armor_ratio, std::int32_t hitgroup,
                            float headshot_mult, bool is_taser) noexcept {
    if (!target.valid() || !g_netvars || !g_cvars) {
        return damage;
    }

    // Reconstructs Autowall_ScaleDamageByArmor (0x40182950).
    if (!is_taser) {
        switch (hitgroup) {
        case 1: // HITGROUP_HEAD
            damage *= (headshot_mult > 0.0f ? headshot_mult : 4.0f);
            break;
        case 2: // HITGROUP_CHEST
            break;
        case 3: // HITGROUP_STOMACH
            damage *= 1.25f;
            break;
        case 6: // HITGROUP_LEFTLEG
        case 7: // HITGROUP_RIGHTLEG
            damage *= 0.75f;
            break;
        default:
            break;
        }
    }

    const std::int32_t armor_val = target.armor(*g_netvars);
    if (armor_val > 0) {
        const bool is_armored_hitgroup =
            (hitgroup == 0 || hitgroup == 2 || hitgroup == 3 || hitgroup == 4 || hitgroup == 5 ||
             (hitgroup == 1 && target.has_helmet(*g_netvars)));
        if (is_armored_hitgroup) {
            const float ratio = armor_ratio * 0.5f;
            float new_damage = damage * ratio;
            if ((damage - new_damage) * 0.5f > static_cast<float>(armor_val)) {
                new_damage = damage - static_cast<float>(armor_val) * 2.0f;
            }
            damage = new_damage;
        }
    }

    return std::max(0.0f, damage);
}

FireBulletResult trace_bullet(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                              const void* weapon_info, const core::Vec3& start,
                              const core::Vec3& end, const sdk::PlayerEntity& target) noexcept {
    FireBulletResult res{};
    if (!g_trace || !g_netvars || !local.valid() || !weapon.valid() || !weapon_info) {
        return res;
    }

    // Read verified CCSWeaponData offsets from 0x40180EA0.
    const auto* winfo = reinterpret_cast<const std::uint8_t*>(weapon_info);
    const std::int32_t base_damage = *reinterpret_cast<const std::int32_t*>(winfo + 0xF0);
    const float headshot_mult = *reinterpret_cast<const float*>(winfo + 0xF4);
    const float armor_ratio = *reinterpret_cast<const float*>(winfo + 0xF8);
    const float penetration = *reinterpret_cast<const float*>(winfo + 0x100);
    const float range = *reinterpret_cast<const float*>(winfo + 0x10C);
    const float range_modifier = *reinterpret_cast<const float*>(winfo + 0x110);

    if (base_damage <= 0 || range <= 0.0f) {
        return res;
    }

    const core::Vec3 dir = vec_normalize({end.x - start.x, end.y - start.y, end.z - start.z});
    if (dir.x == 0.0f && dir.y == 0.0f && dir.z == 0.0f) {
        return res;
    }

    const bool is_taser = (weapon.item_definition_index(*g_netvars) == kItemTaser);
    core::Vec3 cur_pos = start;
    float cur_damage = static_cast<float>(base_damage);
    float cur_distance = 0.0f;
    std::int32_t hits_left = 4;

    engine::TraceFilterSimple filter{local.raw()};
    while (hits_left >= 0 && cur_damage >= 1.0f) {
        const float max_dist = range - cur_distance;
        if (max_dist <= 0.0f) {
            break;
        }
        const core::Vec3 trace_end{
            cur_pos.x + dir.x * max_dist,
            cur_pos.y + dir.y * max_dist,
            cur_pos.z + dir.z * max_dist,
        };

        engine::Ray_t ray{};
        ray.init(cur_pos, trace_end);
        engine::GameTrace enter_trace{};
        g_trace->trace_ray(ray, kMaskShot, &filter, enter_trace);

        if (!is_taser && target.valid()) {
            const core::Vec3 clip_end{
                trace_end.x + dir.x * 40.0f,
                trace_end.y + dir.y * 40.0f,
                trace_end.z + dir.z * 40.0f,
            };
            clip_trace_to_player(cur_pos, clip_end, kMaskShot, target, enter_trace);
        }

        if (enter_trace.fraction == 1.0f) {
            break;
        }

        cur_distance += enter_trace.fraction * max_dist;
        cur_damage *= std::pow(range_modifier, cur_distance * 0.002f);

        if (enter_trace.hit_entity != nullptr &&
            enter_trace.hit_entity == target.raw() &&
            enter_trace.hitgroup != 0 && enter_trace.hitgroup != kHitgroupGear) {
            res.hit = true;
            res.penetrated = (hits_left < 4);
            res.penetration_count = 4 - hits_left;
            res.hitgroup = enter_trace.hitgroup;
            res.hitbox = enter_trace.hitbox;
            res.end_pos = enter_trace.end_pos;
            res.hit_entity = enter_trace.hit_entity;
            res.damage = scale_damage_by_armor(target, cur_damage, armor_ratio,
                                               enter_trace.hitgroup, headshot_mult, is_taser);
            return res;
        }

        const SurfaceDataView surf = get_surface_data(enter_trace.surface.surface_props);
        if (cur_distance > 3000.0f && penetration > 0.0f) {
            break;
        }
        if (surf.penetration_modifier < 0.1f) {
            break;
        }
        if (!handle_bullet_penetration(penetration, enter_trace, cur_pos, dir, hits_left,
                                       cur_damage, local.raw())) {
            break;
        }
    }

    return res;
}

float trace_bullet_dormant(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                           const void* weapon_info, const core::Vec3& start,
                           const core::Vec3& end, const sdk::PlayerEntity& target,
                           std::int32_t hitgroup) noexcept {
    if (!g_trace || !g_netvars || !local.valid() || !weapon.valid() || !weapon_info) {
        return 0.0f;
    }

    const auto* winfo = reinterpret_cast<const std::uint8_t*>(weapon_info);
    const std::int32_t base_damage = *reinterpret_cast<const std::int32_t*>(winfo + 0xF0);
    const float headshot_mult = *reinterpret_cast<const float*>(winfo + 0xF4);
    const float armor_ratio = *reinterpret_cast<const float*>(winfo + 0xF8);
    const float penetration = *reinterpret_cast<const float*>(winfo + 0x100);
    const float range = *reinterpret_cast<const float*>(winfo + 0x10C);
    const float range_modifier = *reinterpret_cast<const float*>(winfo + 0x110);

    const float dx = end.x - start.x;
    const float dy = end.y - start.y;
    const float dz = end.z - start.z;
    const float target_dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (base_damage <= 0 || target_dist <= 1.0f || target_dist > range) {
        return 0.0f;
    }
    const core::Vec3 dir{dx / target_dist, dy / target_dist, dz / target_dist};

    core::Vec3 cur_pos = start;
    float cur_damage = static_cast<float>(base_damage);
    float cur_distance = 0.0f;
    std::int32_t hits_left = 4;
    engine::TraceFilterSimple filter{local.raw()};

    while (hits_left >= 0 && cur_damage >= 1.0f) {
        const float rem = target_dist - cur_distance;
        if (rem <= 0.0f) {
            return scale_damage_by_armor(target, cur_damage, armor_ratio, hitgroup, headshot_mult,
                                         false);
        }
        engine::Ray_t ray{};
        ray.init(cur_pos, end);
        engine::GameTrace enter_trace{};
        g_trace->trace_ray(ray, kMaskShot, &filter, enter_trace);

        if (enter_trace.fraction >= 0.98f) {
            cur_damage *= std::pow(range_modifier, rem * 0.002f);
            return scale_damage_by_armor(target, cur_damage, armor_ratio, hitgroup, headshot_mult,
                                         false);
        }

        const float step_dist = enter_trace.fraction * rem;
        cur_distance += step_dist;
        cur_damage *= std::pow(range_modifier, step_dist * 0.002f);

        const SurfaceDataView surf = get_surface_data(enter_trace.surface.surface_props);
        if (surf.penetration_modifier < 0.1f) {
            return 0.0f;
        }
        if (!handle_bullet_penetration(penetration, enter_trace, cur_pos, dir, hits_left,
                                       cur_damage, local.raw())) {
            return 0.0f;
        }
    }
    return 0.0f;
}

bool is_point_visible(const sdk::PlayerEntity& local, const core::Vec3& start,
                      const core::Vec3& end, const sdk::PlayerEntity& target) noexcept {
    if (!g_trace || !local.valid()) {
        return false;
    }
    engine::Ray_t ray{};
    ray.init(start, end);
    engine::TraceFilterSimple filter{local.raw()};
    engine::GameTrace tr{};
    g_trace->trace_ray(ray, kMaskShot, &filter, tr);
    return tr.fraction > 0.97f || (target.valid() && tr.hit_entity == target.raw());
}

FreestandTraceResult trace_bullet_world(const core::Vec3& start,
                                          const core::Vec3& end) noexcept {
    FreestandTraceResult out{};
    out.end_pos = start;
    if (!g_trace) {
        return out;
    }

    constexpr float kPenetration = 2.5f;
    constexpr float kRange = 8192.0f;
    constexpr float kRangeModifier = 0.98f;
    constexpr float kBaseDamage = 80.0f;

    const float target_dist =
        vec_length({end.x - start.x, end.y - start.y, end.z - start.z});
    if (target_dist < 1e-4f || target_dist > kRange + 16.0f) {
        return out;
    }

    const core::Vec3 dir{(end.x - start.x) / target_dist, (end.y - start.y) / target_dist,
                         (end.z - start.z) / target_dist};
    const float endpoint_dist = target_dist - 0.1f;

    core::Vec3 cur_pos = start;
    float cur_damage = kBaseDamage;
    float travelled = 0.0f;
    std::int32_t hits_left = 4;
    TraceFilterRejectAll filter{};

    for (;;) {
        const float remaining = kRange - travelled;
        if (remaining <= 0.0f) {
            break;
        }
        const core::Vec3 trace_end{
            cur_pos.x + dir.x * remaining,
            cur_pos.y + dir.y * remaining,
            cur_pos.z + dir.z * remaining,
        };

        engine::Ray_t ray{};
        ray.init(cur_pos, trace_end);
        engine::GameTrace enter_trace{};
        g_trace->trace_ray(ray, kMaskFreestanding, &filter, enter_trace);

        const float hit_from_start = vec_length({
            enter_trace.end_pos.x - start.x,
            enter_trace.end_pos.y - start.y,
            enter_trace.end_pos.z - start.z,
        });
        if (hit_from_start >= endpoint_dist) {
            const float to_target = vec_length({
                end.x - cur_pos.x,
                end.y - cur_pos.y,
                end.z - cur_pos.z,
            });
            const float exp_dist = (to_target + travelled) * 0.002f;
            out.damage = cur_damage * std::pow(kRangeModifier, exp_dist);
            out.end_pos = end;
            return out;
        }

        travelled += enter_trace.fraction * remaining;
        cur_damage *= std::pow(kRangeModifier, travelled * 0.002f);
        out.end_pos = enter_trace.end_pos;

        if (enter_trace.fraction >= 1.0f || cur_damage < 1.0f) {
            out.damage = 0.0f;
            return out;
        }

        const SurfaceDataView surf = get_surface_data(enter_trace.surface.surface_props);
        if ((travelled > 3000.0f && kPenetration > 0.0f) || surf.penetration_modifier < 0.1f) {
            hits_left = 0;
        }
        if (!handle_bullet_penetration(kPenetration, enter_trace, cur_pos, dir, hits_left,
                                       cur_damage, nullptr, &filter, kMaskFreestanding)) {
            out.damage = 0.0f;
            return out;
        }
    }

    return out;
}

} // namespace primordial::rage::autowall
