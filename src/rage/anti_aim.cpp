#include "primordial/rage/anti_aim.hpp"

#include "primordial/engine/exploits.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/lagcomp/lagcomp.hpp"
#include "primordial/rage/autowall.hpp"
#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/ui/menu_window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

namespace primordial::anti_aim {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

constexpr std::uint8_t kMoveTypeNoclip = 8;
constexpr std::uint8_t kMoveTypeLadder = 9;

constexpr std::int32_t kFlOnGround = (1 << 0);
constexpr std::int32_t kFlDucking = (1 << 1);

constexpr std::int32_t kInAttack = (1 << 0);
constexpr std::int32_t kInForward = (1 << 3);
constexpr std::int32_t kInBack = (1 << 4);
constexpr std::int32_t kInUse = (1 << 5);
constexpr std::int32_t kInMoveLeft = (1 << 9);
constexpr std::int32_t kInMoveRight = (1 << 10);
constexpr std::int32_t kInAttack2 = (1 << 11);

constexpr std::int16_t kItemRevolver = 64;

enum class ManualDir : std::uint8_t {
    none = 0,
    left = 1,
    back = 2,
    right = 3,
};

struct AntiAimState {
    ManualDir manual_dir{ManualDir::none};
    bool prev_left{false};
    bool prev_back{false};
    bool prev_right{false};

    bool lock_active{false};
    float locked_yaw{0.0f};

    std::uint32_t jitter_step{0};
    std::uint32_t builder_phase{0};
    std::uint32_t builder_delay_counter{0};
    std::int32_t builder_delay_current{1};
    std::size_t builder_state{0};
    std::int32_t builder_delay_mode{0};
    std::int32_t builder_delay{1};
    std::int32_t builder_delay_from{1};
    std::int32_t builder_delay_to{1};
    bool builder_delay_range{false};
    std::int32_t builder_delay_direction{1};
    bool prev_send_packet{true};
    bool micro_flip{false};
    float rotate_offset{0.0f};
    std::uint32_t rng_state{0x1337BEEFu};
    float latched_rand_unit{0.5f};

    bool ab_invert{false};
    bool on_shot_invert{false};
    std::int32_t desync_side{0}; // -1 = Left, +1 = Right, 0 = Off
    float desync_amount_pct{100.0f};
    float freestand_yaw{std::numeric_limits<float>::max()};
    core::Vec3 base_angles{};
    bool has_base_angles{false};

    bool has_tp_angles{false};
    core::Vec3 tp_angles{};
    bool has_fake_angles{false};
    core::Vec3 fake_angles{};
};

AntiAimState g_state{};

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

[[nodiscard]] float next_rand_unit() noexcept {
    g_state.rng_state = g_state.rng_state * 1664525u + 1013904223u;
    return static_cast<float>((g_state.rng_state >> 8) & 0xFFFFu) / 65535.0f;
}

[[nodiscard]] std::string builder_key(std::size_t state, const char* field) {
    return std::string("aa_s") + std::to_string(state) + "_" + field;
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

[[nodiscard]] float angle_fov(const core::Vec3& view, const core::Vec3& target_ang) noexcept {
    const float dp = normalize_yaw(target_ang.x - view.x);
    const float dy = normalize_yaw(target_ang.y - view.y);
    return std::sqrt(dp * dp + dy * dy);
}

[[nodiscard]] bool any_enemy_alive(const AntiAimContext& ctx) noexcept {
    if (!ctx.eng || !ctx.netvars || !ctx.local.valid()) {
        return false;
    }
    const std::int32_t local_team = ctx.local.team(*ctx.netvars);
    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);
    for (std::int32_t i = 1; i <= max_clients; ++i) {
        const sdk::PlayerEntity ent(ctx.eng->get_client_entity(i));
        if (!ent.valid() || ent.raw() == ctx.local.raw() || ent.dormant()) {
            continue;
        }
        if (ent.health(*ctx.netvars) <= 0 || ent.team(*ctx.netvars) == local_team) {
            continue;
        }
        return true;
    }
    return false;
}

[[nodiscard]] bool find_at_target_yaw(const AntiAimContext& ctx, bool by_distance,
                                       float& out_yaw) noexcept {
    if (!ctx.eng || !ctx.netvars || !ctx.local.valid()) {
        return false;
    }
    const core::Vec3 local_org = ctx.local.origin(*ctx.netvars);
    const core::Vec3 voff = ctx.local.view_offset(*ctx.netvars);
    const core::Vec3 local_eye{local_org.x + voff.x, local_org.y + voff.y, local_org.z + voff.z};
    const std::int32_t local_team = ctx.local.team(*ctx.netvars);
    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);

    float best_score = 1e30f;
    float best_yaw = ctx.camera_angles.y;
    bool found = false;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        const sdk::PlayerEntity ent(ctx.eng->get_client_entity(i));
        if (!ent.valid() || ent.raw() == ctx.local.raw() || ent.dormant()) {
            continue;
        }
        if (ent.health(*ctx.netvars) <= 0 || ent.team(*ctx.netvars) == local_team) {
            continue;
        }
        const core::Vec3 ent_org = ent.origin(*ctx.netvars);
        const core::Vec3 ent_eye{ent_org.x, ent_org.y, ent_org.z + 48.0f};
        const core::Vec3 aim = calc_angle(local_eye, ent_eye);

        float score = 0.0f;
        if (by_distance) {
            const float dx = ent_org.x - local_org.x;
            const float dy = ent_org.y - local_org.y;
            const float dz = ent_org.z - local_org.z;
            score = dx * dx + dy * dy + dz * dz;
        } else {
            score = angle_fov(ctx.camera_angles, aim);
        }

        if (score < best_score) {
            best_score = score;
            best_yaw = aim.y;
            found = true;
        }
    }

    if (found) {
        out_yaw = best_yaw;
    }
    return found;
}

[[nodiscard]] bool find_anti_knife_yaw(const AntiAimContext& ctx, float& out_yaw) noexcept {
    if (!ctx.eng || !ctx.netvars || !ctx.local.valid() || !ui::cfg_bool("k266")) {
        return false;
    }
    const core::Vec3 local_org = ctx.local.origin(*ctx.netvars);
    const std::int32_t local_team = ctx.local.team(*ctx.netvars);
    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);

    float best_dist_sq = 240.0f * 240.0f;
    float best_yaw = 0.0f;
    bool found = false;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        const sdk::PlayerEntity ent(ctx.eng->get_client_entity(i));
        if (!ent.valid() || ent.raw() == ctx.local.raw() || ent.dormant()) {
            continue;
        }
        if (ent.health(*ctx.netvars) <= 0 || ent.team(*ctx.netvars) == local_team) {
            continue;
        }
        const sdk::WeaponEntity enemy_wpn(
            ctx.eng->get_client_entity_from_handle(ent.active_weapon_handle(*ctx.netvars)));
        const void* enemy_wpn_info =
            (enemy_wpn.valid() && ctx.prediction)
                ? ctx.prediction->get_weapon_info(enemy_wpn.item_definition_index(*ctx.netvars))
                : nullptr;
        if (!enemy_wpn_info || engine::EnginePrediction::weapon_type(enemy_wpn_info) != 0) {
            continue;
        }
        const core::Vec3 ent_org = ent.origin(*ctx.netvars);
        const float dx = ent_org.x - local_org.x;
        const float dy = ent_org.y - local_org.y;
        const float dz = ent_org.z - local_org.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_dist_sq) {
            best_dist_sq = d2;
            best_yaw = normalize_yaw(std::atan2(dy, dx) * kRadToDeg);
            found = true;
        }
    }

    if (found) {
        out_yaw = best_yaw;
    }
    return found;
}

struct FreestandingScore {
    std::int32_t maximum_distance{0};
    std::int32_t total_distance{0};
    std::int32_t damage{0};
    core::Vec3 direction{};
};

struct FreestandingRay {
    bool enabled{false};
    core::Vec3 start{};
    core::Vec3 end{};
};

[[nodiscard]] core::Vec3 vec_advance(const core::Vec3& a, const core::Vec3& dir,
                                     float dist) noexcept {
    return {a.x + dir.x * dist, a.y + dir.y * dist, a.z + dir.z * dist};
}

[[nodiscard]] float vec_length(const core::Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

[[nodiscard]] bool freestanding_difference(
    const std::array<FreestandingScore, 3>& scores) noexcept {
    if (scores[1].damage == scores[0].damage &&
        scores[1].maximum_distance == scores[0].maximum_distance) {
        return false;
    }
    std::int32_t min_dmg = std::numeric_limits<std::int32_t>::max();
    std::int32_t max_dmg = std::numeric_limits<std::int32_t>::min();
    std::int32_t min_dist = std::numeric_limits<std::int32_t>::max();
    std::int32_t max_dist = std::numeric_limits<std::int32_t>::min();
    for (const auto& score : scores) {
        min_dmg = std::min(min_dmg, score.damage);
        max_dmg = std::max(max_dmg, score.damage);
        min_dist = std::min(min_dist, score.maximum_distance);
        max_dist = std::max(max_dist, score.maximum_distance);
    }
    return (min_dmg == 0 && max_dmg != 0) ||
           (min_dist < 50 && ((max_dmg - min_dmg) > 5 || (max_dist - min_dist) > 25));
}

[[nodiscard]] std::size_t select_freestanding_side(
    const std::array<FreestandingScore, 3>& scores) noexcept {
    if (scores[2].damage == 0) {
        if (scores[0].damage == 0 && scores[1].damage != 0) {
            return 0;
        }
        if (scores[0].damage != 0 && scores[1].damage == 0) {
            return 1;
        }
    }
    std::size_t selected = 0;
    for (std::size_t i = 1; i < scores.size(); ++i) {
        if (scores[i].damage < scores[selected].damage ||
            (scores[i].damage == scores[selected].damage &&
             scores[i].total_distance < scores[selected].total_distance)) {
            selected = i;
        }
    }
    return selected;
}

[[nodiscard]] bool find_freestanding_yaw(const AntiAimContext& ctx, float view_yaw,
                                          float& out_yaw) noexcept {
    (void)view_yaw;
    constexpr float kInvalidYaw = std::numeric_limits<float>::max();
    if (!ctx.eng || !ctx.trace || !ctx.netvars || !ctx.local.valid() ||
        !ui::cfg_key_active("k322")) {
        g_state.freestand_yaw = kInvalidYaw;
        return false;
    }

    const std::int32_t flags = ctx.local.flags(*ctx.netvars);
    const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
    const float speed2d = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    const bool in_air = (flags & kFlOnGround) == 0;
    const bool moving = !in_air && speed2d > 5.0f;
    const bool standing = !in_air && !moving;

    const bool any_state_cfg = ui::cfg_multi("k323", 0) || ui::cfg_multi("k323", 1) ||
                               ui::cfg_multi("k323", 2);
    const bool state_ok = any_state_cfg
                              ? ((standing && ui::cfg_multi("k323", 0)) ||
                                 (moving && ui::cfg_multi("k323", 1)) ||
                                 (in_air && ui::cfg_multi("k323", 2)))
                              : (standing || moving);
    if (!state_ok) {
        g_state.freestand_yaw = kInvalidYaw;
        return false;
    }

    const core::Vec3 local_org = ctx.local.origin(*ctx.netvars);
    const core::Vec3 voff = ctx.local.view_offset(*ctx.netvars);
    const bool crouched = !engine::exploits::is_fakeducking() && (flags & kFlDucking) != 0;
    const core::Vec3 start{
        local_org.x,
        local_org.y,
        local_org.z + (crouched ? (voff.z + 4.0f) : 68.0f),
    };
    const core::Vec3 local_eye{local_org.x + voff.x, local_org.y + voff.y, local_org.z + voff.z};

    // Target selection matching k324 (0=Crosshair, 1=Distance, 2=Health), with dormant fallback.
    const std::size_t ts_mode = ui::cfg_index("k324", 0);
    const std::int32_t local_team = ctx.local.team(*ctx.netvars);
    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);

    float best_score = 1e30f;
    core::Vec3 target_head{};
    bool has_enemy = false;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        const sdk::PlayerEntity ent(ctx.eng->get_client_entity(i));
        if (!ent.valid() || ent.raw() == ctx.local.raw()) {
            continue;
        }
        const std::int32_t hp = ent.health(*ctx.netvars);
        if (hp <= 0 || ent.team(*ctx.netvars) == local_team) {
            continue;
        }
        core::Vec3 tgt_head{};
        if (!ent.dormant()) {
            const core::Vec3 ent_org = ent.origin(*ctx.netvars);
            const bool enemy_crouch = (ent.flags(*ctx.netvars) & kFlDucking) != 0;
            tgt_head = {ent_org.x, ent_org.y, ent_org.z + (enemy_crouch ? 46.0f : 64.0f)};
        } else {
            const lagcomp::PlayerEntry* entry = lagcomp::get_entry_const(i);
            if (!entry || !entry->has_dormant_data) {
                continue;
            }
            tgt_head = {entry->last_dormant_origin.x, entry->last_dormant_origin.y,
                        entry->last_dormant_origin.z + 64.0f};
        }

        const core::Vec3 ang = calc_angle(local_eye, tgt_head);
        float score = 0.0f;
        if (ts_mode == 1) {
            const float dx = tgt_head.x - local_eye.x;
            const float dy = tgt_head.y - local_eye.y;
            const float dz = tgt_head.z - local_eye.z;
            score = dx * dx + dy * dy + dz * dz;
        } else if (ts_mode == 2) {
            score = static_cast<float>(hp);
        } else {
            score = angle_fov(ctx.camera_angles, ang);
        }
        if (score < best_score) {
            best_score = score;
            target_head = tgt_head;
            has_enemy = true;
        }
    }

    if (!has_enemy) {
        g_state.freestand_yaw = kInvalidYaw;
        return false;
    }

    // Reconstructs Skeet find_freestanding_direction / build_freestanding_rays / resolve_freestanding_yaw.
    const float dx = target_head.x - start.x;
    const float dy = target_head.y - start.y;
    const float inv_planar =
        1.0f / (std::sqrt(dx * dx + dy * dy) + std::numeric_limits<float>::epsilon());
    const core::Vec3 forward{dx * inv_planar, dy * inv_planar, 0.0f};
    core::Vec3 side{};
    if (forward.x == 0.0f && forward.y == 0.0f) {
        side = {0.0f, -1.0f, 0.0f};
    } else {
        side = {forward.y, -forward.x, 0.0f};
        const float inv_side = 1.0f / (vec_length(side) + std::numeric_limits<float>::epsilon());
        side.x *= inv_side;
        side.y *= inv_side;
        side.z *= inv_side;
    }

    std::array<FreestandingScore, 3> scores{};
    scores[0].direction = side;
    scores[1].direction = {-side.x, -side.y, -side.z};
    scores[2].direction = {-forward.x, -forward.y, -forward.z};

    const core::Vec3 left12 = vec_advance(start, scores[0].direction, 12.0f);
    const core::Vec3 right12 = vec_advance(start, scores[1].direction, 12.0f);
    const core::Vec3 left22 = vec_advance(start, scores[0].direction, 22.0f);
    const core::Vec3 right22 = vec_advance(start, scores[1].direction, 22.0f);
    const core::Vec3 positive{target_head.x + side.x * 50.0f, target_head.y + side.y * 50.0f,
                              target_head.z + side.z * 50.0f};
    const core::Vec3 negative{target_head.x - side.x * 50.0f, target_head.y - side.y * 50.0f,
                              target_head.z - side.z * 50.0f};

    std::array<FreestandingRay, 12> rays{{
        {true, left12, target_head},
        {true, right12, target_head},
        {true, start, target_head},
        {true, left22, target_head},
        {true, right22, target_head},
        {false, {}, {}},
        {true, left22, positive},
        {true, right22, positive},
        {true, start, positive},
        {true, left22, negative},
        {true, right22, negative},
        {true, start, negative},
    }};

    for (std::size_t i = 0; i < rays.size(); ++i) {
        FreestandingRay ray = rays[i];
        if (!ray.enabled) {
            continue;
        }
        auto& score = scores[i % 3];
        if ((ctx.trace->get_point_contents(ray.start, 1u) & 1) != 0) {
            if (i < 6 || (i % 3) == 2 || score.total_distance == 0) {
                continue;
            }
            ray.start = vec_advance(start, score.direction, 10.0f);
        }

        const auto hit = rage::autowall::trace_bullet_world(ray.start, ray.end);
        const std::int32_t dmg = static_cast<std::int32_t>(hit.damage);
        if (dmg > 0) {
            score.damage += dmg;
        }
        const float travelled = vec_length(
            {hit.end_pos.x - ray.start.x, hit.end_pos.y - ray.start.y, hit.end_pos.z - ray.start.z});
        const float requested =
            vec_length({ray.end.x - ray.start.x, ray.end.y - ray.start.y, ray.end.z - ray.start.z});
        const float step = (requested > 1e-4f) ? ((travelled / requested) * 100.0f / 25.0f) : 0.0f;
        const std::int32_t quantized =
            static_cast<std::int32_t>(std::round(step) * 25.0f + 0.5f);
        score.total_distance += quantized;
        score.maximum_distance = std::max(score.maximum_distance, quantized);
    }

    const std::int32_t total_damage =
        scores[0].damage + scores[1].damage + scores[2].damage;

    if (freestanding_difference(scores)) {
        const std::size_t selected = select_freestanding_side(scores);
        const core::Vec3& dir = scores[selected].direction;
        g_state.freestand_yaw = normalize_yaw(std::atan2(dir.y, dir.x) * kRadToDeg);
    } else if (total_damage > 0) {
        g_state.freestand_yaw = kInvalidYaw;
    }

    if (g_state.freestand_yaw == kInvalidYaw) {
        return false;
    }
    out_yaw = g_state.freestand_yaw;
    return true;
}

[[nodiscard]] std::int32_t choose_peek_desync_side(const AntiAimContext& ctx, float base_yaw,
                                                   bool peek_fake,
                                                   std::int32_t fallback_side) noexcept {
    if (!ctx.trace || !ctx.netvars || !ctx.local.valid()) {
        return fallback_side;
    }
    const core::Vec3 local_org = ctx.local.origin(*ctx.netvars);
    const core::Vec3 voff = ctx.local.view_offset(*ctx.netvars);
    const core::Vec3 eye{local_org.x + voff.x, local_org.y + voff.y, local_org.z + voff.z};

    engine::TraceFilterSimple filter(ctx.local.raw(), engine::kCollisionGroupPlayerMovement);
    float frac[2] = {1.0f, 1.0f};
    for (int i = 0; i < 2; ++i) {
        const float yaw_rad = (base_yaw + (i == 0 ? 90.0f : -90.0f)) * kDegToRad;
        const core::Vec3 end{eye.x + std::cos(yaw_rad) * 48.0f,
                             eye.y + std::sin(yaw_rad) * 48.0f, eye.z};
        engine::Ray_t ray{};
        ray.init(eye, end);
        engine::GameTrace tr{};
        ctx.trace->trace_ray(ray, engine::kMaskSolidBrushOnly, &filter, tr);
        frac[i] = tr.fraction;
    }
    if (std::fabs(frac[0] - frac[1]) < 0.05f) {
        return fallback_side;
    }
    // Side 0 = +90 (left), Side 1 = -90 (right). Shorter wall fraction = occluded wall side.
    const std::int32_t wall_side = (frac[0] < frac[1]) ? -1 : 1;
    return peek_fake ? -wall_side : wall_side;
}

[[nodiscard]] bool is_grenade_throwing(const AntiAimContext& ctx,
                                       const sdk::UserCmd* cmd) noexcept {
    if (!ctx.active_weapon.valid() || !ctx.netvars) {
        return false;
    }
    const std::int32_t wtype =
        ctx.weapon_info ? engine::EnginePrediction::weapon_type(ctx.weapon_info) : -1;
    if (wtype != 9) {
        return false;
    }
    const float throw_t = ctx.active_weapon.throw_time(*ctx.netvars);
    if (throw_t > 0.0f) {
        return true;
    }
    const bool pin_pulled = ctx.active_weapon.pin_pulled(*ctx.netvars);
    return pin_pulled && ((cmd->buttons & (kInAttack | kInAttack2)) == 0);
}

[[nodiscard]] bool is_shooting_this_tick(const AntiAimContext& ctx,
                                       const sdk::UserCmd* cmd) noexcept {
    if (!ctx.can_fire || !ctx.active_weapon.valid() || !ctx.netvars) {
        return false;
    }
    const std::int32_t wtype =
        ctx.weapon_info ? engine::EnginePrediction::weapon_type(ctx.weapon_info) : -1;
    if (wtype == 0) {
        return (cmd->buttons & (kInAttack | kInAttack2)) != 0;
    }
    if (wtype > 0 && wtype < 7) {
        if (ctx.active_weapon.item_definition_index(*ctx.netvars) == kItemRevolver) {
            return (cmd->buttons & kInAttack) != 0;
        }
        return (cmd->buttons & kInAttack) != 0;
    }
    return false;
}

void update_manual_direction() noexcept {
    const bool left = ui::cfg_key_active("k275");
    const bool back = ui::cfg_key_active("k277");
    const bool right = ui::cfg_key_active("k279");

    if (left && !g_state.prev_left) {
        g_state.manual_dir = ManualDir::left;
    } else if (back && !g_state.prev_back) {
        g_state.manual_dir = ManualDir::back;
    } else if (right && !g_state.prev_right) {
        g_state.manual_dir = ManualDir::right;
    } else if ((g_state.manual_dir == ManualDir::left && !left) ||
               (g_state.manual_dir == ManualDir::back && !back) ||
               (g_state.manual_dir == ManualDir::right && !right)) {
        g_state.manual_dir = left ? ManualDir::left
                                  : (back ? ManualDir::back
                                          : (right ? ManualDir::right : ManualDir::none));
    }

    g_state.prev_left = left;
    g_state.prev_back = back;
    g_state.prev_right = right;
}

enum class LegButtonPolicy : std::uint8_t {
    passthrough = 0,
    normal = 1,
    invert = 2,
    clear = 3,
};

void apply_leg_slide_impl(sdk::UserCmd* cmd, LegButtonPolicy policy) noexcept {
    if (policy == LegButtonPolicy::passthrough) {
        return;
    }

    cmd->buttons &= ~(kInForward | kInBack | kInMoveLeft | kInMoveRight);
    if (policy == LegButtonPolicy::clear) {
        return;
    }

    if (policy == LegButtonPolicy::invert) {
        if (cmd->forward_move > 0.0f) {
            cmd->buttons |= kInBack;
        } else if (cmd->forward_move < 0.0f) {
            cmd->buttons |= kInForward;
        }
        if (cmd->side_move > 0.0f) {
            cmd->buttons |= kInMoveLeft;
        } else if (cmd->side_move < 0.0f) {
            cmd->buttons |= kInMoveRight;
        }
    } else {
        if (cmd->forward_move > 0.0f) {
            cmd->buttons |= kInForward;
        } else if (cmd->forward_move < 0.0f) {
            cmd->buttons |= kInBack;
        }
        if (cmd->side_move > 0.0f) {
            cmd->buttons |= kInMoveRight;
        } else if (cmd->side_move < 0.0f) {
            cmd->buttons |= kInMoveLeft;
        }
    }
}

} // namespace

void reset_state() noexcept {
    g_state = AntiAimState{};
}

void notify_enemy_shot(std::int32_t /*shooter_index*/) noexcept {
    if (ui::cfg_bool("k319")) {
        g_state.ab_invert = !g_state.ab_invert;
    }
}

bool process_create_move(const AntiAimContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!cmd || !ctx.local.valid() || !ctx.netvars) {
        return false;
    }
    if (ui::get_menu_window().is_legit_mode() || !ui::cfg_key_active("k264")) {
        g_state.has_tp_angles = false;
        g_state.lock_active = false;
        return false;
    }
    if (ui::cfg_multi("k265", 0) && engine::exploits::is_freeze_period_active()) {
        g_state.has_tp_angles = false;
        return false;
    }
    if (ui::cfg_multi("k265", 1) && !any_enemy_alive(ctx)) {
        g_state.has_tp_angles = false;
        return false;
    }

    const std::uint8_t mtype = ctx.local.move_type();
    if (mtype == kMoveTypeNoclip || mtype == kMoveTypeLadder) {
        g_state.has_tp_angles = false;
        return false;
    }
    if (is_grenade_throwing(ctx, cmd)) {
        return false;
    }
    if (is_shooting_this_tick(ctx, cmd)) {
        const std::size_t on_shot_mode = ui::cfg_index("k320", 0);
        if (on_shot_mode == 1) {
            g_state.on_shot_invert = !g_state.on_shot_invert;
        } else if (on_shot_mode == 3) {
            g_state.on_shot_invert = (next_rand_unit() >= 0.5f);
        }
        return false;
    }

    const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
    const float speed2d = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    const std::int32_t local_flags = ctx.local.flags(*ctx.netvars);
    const bool on_ground = (local_flags & kFlOnGround) != 0;
    const bool ducking = (local_flags & kFlDucking) != 0;
    std::size_t raw_state = 1; // Standing
    if (!on_ground) raw_state = ducking ? 5 : 4;
    else if (ducking) raw_state = speed2d > 5.0f ? 7 : 6;
    else if (ctx.slow_walking) raw_state = 3;
    else if (speed2d > 5.0f) raw_state = 2;
    const bool fakelag_active = engine::exploits::get_fakelag_fraction() > 0.0f;
    std::size_t active_state = raw_state;
    if (fakelag_active && ui::cfg_bool(builder_key(8, "override").c_str())) active_state = 8;
    if (active_state == 5 && !ui::cfg_bool(builder_key(5, "override").c_str())) active_state = 4;
    if (active_state == 7 && !ui::cfg_bool(builder_key(7, "override").c_str())) active_state = 6;
    if (!ui::cfg_bool(builder_key(active_state, "override").c_str())) active_state = 0;
    const bool in_use = (cmd->buttons & kInUse) != 0;

    // On IN_USE (E), disable pitch/yaw/rotate/jitter/body-lean AA immediately around camera
    // angles while keeping desync active below.
    float out_pitch = ctx.camera_angles.x;
    float base_yaw = ctx.camera_angles.y;
    float lean_roll = 0.0f;
    bool freestanding_active = false;

    if (!in_use) {
        update_manual_direction();

        // Pitch (k293): 0=None, 1=Down, 2=Up, 3=Zero, 4=Jitter
        switch (ui::cfg_index("k293", 0)) {
        case 1:
            out_pitch = 89.0f;
            break;
        case 2:
            out_pitch = -89.0f;
            break;
        case 3:
            out_pitch = 0.0f;
            break;
        case 4:
            out_pitch = ((g_state.jitter_step & 1u) != 0u) ? 89.0f : -89.0f;
            break;
        default:
            break;
        }

        // Lock Angle (k273) freezes base viewangle yaw while held/toggled.
        if (ui::cfg_key_active("k273")) {
            if (!g_state.lock_active) {
                g_state.locked_yaw = ctx.camera_angles.y;
                g_state.lock_active = true;
            }
        } else {
            g_state.lock_active = false;
        }

        const float view_yaw = g_state.lock_active ? g_state.locked_yaw : ctx.camera_angles.y;
        base_yaw = 0.0f;
        bool anti_knife_active = false;
        bool normal_yaw_base = false;

        if (find_anti_knife_yaw(ctx, base_yaw)) {
            anti_knife_active = true;
            g_state.freestand_yaw = std::numeric_limits<float>::max();
        } else if (g_state.manual_dir != ManualDir::none) {
            g_state.freestand_yaw = std::numeric_limits<float>::max();
            base_yaw = view_yaw;
            switch (g_state.manual_dir) {
            case ManualDir::left:
                base_yaw += 90.0f;
                break;
            case ManualDir::back:
                base_yaw += 180.0f;
                break;
            case ManualDir::right:
                base_yaw -= 90.0f;
                break;
            default:
                break;
            }
        } else if (find_freestanding_yaw(ctx, view_yaw, base_yaw)) {
            freestanding_active = true;
        } else {
            normal_yaw_base = true;
            // Yaw Base (k294): 0=None, 1=Viewangle, 2=At Target (Crosshair), 3=At Target (Distance), 4=Velocity
            // Primordial's Viewangle / At Target / Velocity bases default to backwards (+180 deg) at Yaw Add = 0.
            switch (ui::cfg_index("k294", 0)) {
            case 1:
                base_yaw = view_yaw + 180.0f;
                break;
            case 2:
                if (!find_at_target_yaw(ctx, false, base_yaw)) {
                    base_yaw = view_yaw;
                }
                base_yaw += 180.0f;
                break;
            case 3:
                if (!find_at_target_yaw(ctx, true, base_yaw)) {
                    base_yaw = view_yaw;
                }
                base_yaw += 180.0f;
                break;
            case 4: {
                const float spd_sq = vel.x * vel.x + vel.y * vel.y;
                base_yaw = (spd_sq > 100.0f) ? (std::atan2(vel.y, vel.x) * kRadToDeg) : view_yaw;
                base_yaw += 180.0f;
                break;
            }
            case 0:
            default:
                base_yaw = 0.0f;
                break;
            }
        }

        if (freestanding_active && ui::cfg_bool(builder_key(9, "override").c_str())) {
            active_state = 9;
        }
        if (active_state != g_state.builder_state) {
            g_state.builder_state = active_state;
            g_state.builder_phase = 0;
            g_state.builder_delay_counter = 0;
            g_state.builder_delay_current = 1;
        }
        if (active_state != 0) {
            g_state.builder_delay_mode = static_cast<std::int32_t>(ui::cfg_index(builder_key(active_state, "delay_mode").c_str(), 0));
            g_state.builder_delay = std::clamp(static_cast<std::int32_t>(ui::cfg_float(builder_key(active_state, "delay").c_str(), 1.0f)), 1, 16);
            g_state.builder_delay_range = ui::cfg_bool(builder_key(active_state, "delay_range").c_str());
            g_state.builder_delay_from = std::clamp(static_cast<std::int32_t>(ui::cfg_float(builder_key(active_state, "delay_from").c_str(), 1.0f)), 1, 16);
            g_state.builder_delay_to = std::clamp(static_cast<std::int32_t>(ui::cfg_float(builder_key(active_state, "delay_to").c_str(), 1.0f)), 1, 16);
        }
        if (normal_yaw_base) {
            const float yaw_offset = active_state == 0
                ? ui::cfg_float("k295", 0.0f)
                : ui::cfg_float(builder_key(active_state, "yaw").c_str(), 0.0f);
            base_yaw += yaw_offset;
        }

        const std::uint32_t builder_phase = active_state == 0 ? g_state.jitter_step : g_state.builder_phase;
        const bool manual_block_jit =
            (g_state.manual_dir != ManualDir::none) && ui::cfg_bool("k280");
        const bool auto_block_jit = freestanding_active && ui::cfg_bool("k325");
        if (active_state != 0) {
            const bool add_yaw = ui::cfg_bool(builder_key(active_state, "add_yaw").c_str());
            if (add_yaw) {
                const char* side = (builder_phase & 1u) ? "yaw_right" : "yaw_left";
                base_yaw += ui::cfg_float(builder_key(active_state, side).c_str(), 0.0f);
            }
            const std::size_t modifier = ui::cfg_index(builder_key(active_state, "modifier").c_str(), 0);
            const float degree = std::clamp(ui::cfg_float(builder_key(active_state, "degree").c_str(), 0.0f), 0.0f, 180.0f);
            if (modifier != 0 && !anti_knife_active && !manual_block_jit && !auto_block_jit) {
                float delta = 0.0f;
                switch (modifier) {
                case 1: delta = (builder_phase & 1u) ? degree : -degree; break;
                case 2: delta = (g_state.latched_rand_unit * 2.0f - 1.0f) * degree; break;
                case 3: {
                    static constexpr float kWays[4] = {-1.0f, -0.333333f, 0.333333f, 1.0f};
                    delta = kWays[builder_phase % 4u] * degree;
                    break;
                }
                case 4: {
                    const float t = static_cast<float>(builder_phase % 32u) / 16.0f;
                    const float progress = t <= 1.0f ? t : 2.0f - t;
                    delta = -degree + (2.0f * degree * progress);
                    break;
                }
                case 5: {
                    static constexpr float kSkitter[12] = {1.0f, -1.0f, 0.5f, -0.5f, 0.25f, -0.25f,
                                                            0.75f, -0.75f, 0.0f, 0.5f, -0.5f, 0.0f};
                    delta = kSkitter[builder_phase % 12u] * degree;
                    break;
                }
                }
                base_yaw += delta;
            }
        }

        // Rotate (k296 / k297 Range / k298 Speed)
        const bool manual_block_rot =
            (g_state.manual_dir != ManualDir::none) && ui::cfg_bool("k281");
        const bool auto_block_rot = freestanding_active && ui::cfg_bool("k326");
        if (active_state == 0 && ui::cfg_bool("k296") && !anti_knife_active && !manual_block_rot && !auto_block_rot) {
            const float range = std::clamp(ui::cfg_float("k297", 90.0f), 0.0f, 360.0f);
            const float speed = std::clamp(ui::cfg_float("k298", 50.0f), 0.0f, 100.0f);
            if (range > 0.1f && speed > 0.1f) {
                const float step_deg = speed * 0.2f;
                g_state.rotate_offset = std::fmod(g_state.rotate_offset + step_deg, range * 2.0f);
                const float tri = (g_state.rotate_offset <= range)
                                      ? g_state.rotate_offset
                                      : (range * 2.0f - g_state.rotate_offset);
                base_yaw += tri - range * 0.5f;
            }
        } else {
            g_state.rotate_offset = 0.0f;
        }

        // Jitter (k299 Mode: 0=None, 1=Static, 2=Random; k300 Type: Offset/Center/3-Way/5-Way; k301 Add)
        const std::size_t jit_mode = active_state == 0 ? ui::cfg_index("k299", 0) : 0;
        if (jit_mode != 0 && !anti_knife_active && !manual_block_jit && !auto_block_jit) {
            const float jit_add = ui::cfg_float("k301", 0.0f);
            const std::size_t jit_type = ui::cfg_index("k300", 0);
            if (jit_mode == 2) {
                if (jit_type == 0) {
                    base_yaw += g_state.latched_rand_unit * jit_add;
                } else {
                    base_yaw += (g_state.latched_rand_unit * 2.0f - 1.0f) * jit_add;
                }
            } else {
                switch (jit_type) {
                case 1: // Center
                    base_yaw += ((g_state.jitter_step & 1u) != 0u) ? jit_add : -jit_add;
                    break;
                case 2: { // 3-Way
                    static constexpr float k3Way[3] = {1.0f, 0.0f, -1.0f};
                    base_yaw += k3Way[g_state.jitter_step % 3u] * jit_add;
                    break;
                }
                case 3: { // 5-Way
                    static constexpr float k5Way[5] = {1.0f, 0.5f, 0.0f, -0.5f, -1.0f};
                    base_yaw += k5Way[g_state.jitter_step % 5u] * jit_add;
                    break;
                }
                case 0: // Offset
                default:
                    if ((g_state.jitter_step & 1u) == 0u) {
                        base_yaw += jit_add;
                    }
                    break;
                }
            }
        }

        // Body Lean / Roll (k302 Mode, k303 Value, k304 Jitter %, k305 Moving Body Lean, k285 Invert)
        const std::size_t lean_mode = ui::cfg_index("k302", 0);
        if (lean_mode != 0 && (speed2d <= 5.0f || ui::cfg_bool("k305"))) {
            float lean_val = std::clamp(ui::cfg_float("k303", 0.0f), -50.0f, 50.0f);
            if (ui::cfg_key_active("k285")) {
                lean_val = -lean_val;
            }
            const float jit_scale = std::clamp(ui::cfg_float("k304", 0.0f), 0.0f, 100.0f) / 100.0f;
            switch (lean_mode) {
            case 1: // Static
                lean_roll = lean_val;
                break;
            case 2: // Static Jitter
                lean_roll = ((g_state.jitter_step & 1u) != 0u) ? lean_val : (lean_val * (1.0f - jit_scale * 2.0f));
                break;
            case 3: // Random Jitter
                lean_roll = lean_val * (1.0f - next_rand_unit() * jit_scale * 2.0f);
                break;
            case 4: // Sway
                lean_roll = lean_val * std::sin(static_cast<float>(g_state.jitter_step) * 0.25f);
                break;
            default:
                break;
            }
            lean_roll = std::clamp(lean_roll, -50.0f, 50.0f);
        }
    } else {
        g_state.rotate_offset = 0.0f;
        g_state.freestand_yaw = std::numeric_limits<float>::max();
    }

    const auto state_key = [](std::size_t state, const char* field) -> std::string {
        if (state == 0) {
            if (std::strcmp(field, "side") == 0) return "k315";
            if (std::strcmp(field, "default_side") == 0) return "k316";
            if (std::strcmp(field, "left") == 0) return "k317";
            if (std::strcmp(field, "right") == 0) return "k318";
        }
        return builder_key(state, field);
    };
    std::size_t side_mode = ui::cfg_index(state_key(active_state, "side").c_str(), 0);
    if (active_state != 0 && !ui::cfg_bool(builder_key(active_state, "body_yaw").c_str())) side_mode = 0;
    const std::int32_t default_side =
        (ui::cfg_index(state_key(active_state, "default_side").c_str(), 0) == 0) ? -1 : 1;
    const std::uint32_t profile_phase = active_state == 0 ? g_state.jitter_step : g_state.builder_phase;

    std::int32_t desync_side = 0;
    switch (side_mode) {
    case 1:
        desync_side = -1;
        break;
    case 2:
        desync_side = 1;
        break;
    case 3:
        desync_side = ((profile_phase & 1u) != 0u) ? 1 : -1;
        break;
    case 4:
        desync_side = choose_peek_desync_side(ctx, base_yaw, true, default_side);
        break;
    case 5:
        desync_side = choose_peek_desync_side(ctx, base_yaw, false, default_side);
        break;
    case 6: // Body Sway
        desync_side = (std::sin(static_cast<float>(profile_phase) * 0.2f) >= 0.0f) ? 1 : -1;
        break;
    case 0:
    default:
        desync_side = 0;
        break;
    }

    if (desync_side != 0) {
        if (active_state != 0 && ui::cfg_bool(builder_key(active_state, "body_jitter").c_str())) {
            desync_side = (profile_phase & 1u) ? 1 : -1;
        }
        if (ui::cfg_key_active("k283")) {
            desync_side = -desync_side;
        }
        if (g_state.ab_invert) {
            desync_side = -desync_side;
        }
        if (ui::cfg_index("k320", 0) != 0 && g_state.on_shot_invert) {
            desync_side = -desync_side;
        }
    }

    g_state.desync_side = desync_side;
    float desync_amount = ui::cfg_float(state_key(active_state, desync_side < 0 ? "left" : "right").c_str(), 100.0f);
    if (active_state != 0 && ui::cfg_bool(builder_key(active_state, "body_yaw").c_str())) {
        const char* limit = desync_side < 0 ? "left_limit" : "right_limit";
        const float side_limit = std::clamp(ui::cfg_float(builder_key(active_state, limit).c_str(), 60.0f), 0.0f, 60.0f);
        desync_amount *= side_limit / 60.0f;
    }
    g_state.desync_amount_pct = std::clamp(desync_amount, 0.0f, 100.0f);

    cmd->view_angles.x = std::clamp(out_pitch, -89.0f, 89.0f);
    cmd->view_angles.y = normalize_yaw(base_yaw);
    cmd->view_angles.z = lean_roll;

    g_state.base_angles = cmd->view_angles;
    g_state.has_base_angles = true;
    return true;
}

void apply_leg_slide(sdk::UserCmd* cmd, bool in_air) noexcept {
    if (!cmd) {
        return;
    }
    const std::size_t mode = ui::cfg_index("k271", 0);
    LegButtonPolicy policy = LegButtonPolicy::passthrough;
    if (mode == 1) {
        policy = LegButtonPolicy::normal;
    } else if (mode == 2) {
        policy = in_air ? LegButtonPolicy::normal : LegButtonPolicy::invert;
    } else if (mode == 3) {
        if (in_air) {
            policy = LegButtonPolicy::normal;
        } else {
            policy = ((cmd->command_number & 1) != 0) ? LegButtonPolicy::invert
                                                     : LegButtonPolicy::normal;
        }
    } else if (mode == 4) {
        // Clear IN_FORWARD/BACK/MOVELEFT/MOVERIGHT (0x618u) so server/client
        // SetUpMovement keeps m_iMoveState == 0 and m_bStrafing == 0 while moving.
        policy = LegButtonPolicy::clear;
    }
    apply_leg_slide_impl(cmd, policy);
}

bool apply_desync_post(const AntiAimContext& ctx, sdk::UserCmd* cmd, bool send_packet,
                       core::Vec3& out_real_angles, core::Vec3& out_fake_angles) noexcept {
    if (!cmd || !g_state.has_base_angles) {
        return false;
    }
    out_real_angles = g_state.base_angles;

    const float desync_frac = std::clamp(g_state.desync_amount_pct / 100.0f, 0.0f, 1.0f);
    const float max_visual_delta = 58.0f * desync_frac;
    out_fake_angles = {
        g_state.base_angles.x,
        normalize_yaw(g_state.base_angles.y +
                      static_cast<float>(g_state.desync_side) * max_visual_delta),
        0.0f,
    };

    if (g_state.desync_side == 0 || desync_frac <= 0.01f) {
        g_state.has_fake_angles = false;
        return false;
    }

    bool cmd_modified = false;

    if (!send_packet) {
        cmd->view_angles.y = normalize_yaw(
            g_state.base_angles.y +
            static_cast<float>(g_state.desync_side) * (120.0f * desync_frac));
        cmd_modified = true;
    }

    // LBY breaker micromovement when standing still (Skeet precalculation.cpp):
    // alternate +-1.01f (duck-compensated via 1 / (1 - 0.66 * duck)) without cos(pitch) division
    // so WalkMove wishspeed stays ~1.01 u/s and never accelerates or twitches player origin.
    if (!ctx.slow_walking && ctx.local.valid() && ctx.netvars &&
        (ctx.local.flags(*ctx.netvars) & kFlOnGround) != 0) {
        const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
        const float speed2d = std::sqrt(vel.x * vel.x + vel.y * vel.y);
        if (speed2d < 5.0f && std::fabs(cmd->forward_move) < 1.1f &&
            std::fabs(cmd->side_move) < 1.1f) {
            const bool ducking =
                (cmd->buttons & (1 << 2)) != 0 ||
                (ctx.local.flags(*ctx.netvars) & kFlDucking) != 0;
            g_state.micro_flip = !g_state.micro_flip;
            float amount = g_state.micro_flip ? 1.01f : -1.01f;
            if (ducking) {
                const float duck = std::clamp(ctx.local.duck_amount(*ctx.netvars), 0.0f, 1.0f);
                const float denom = std::max(0.34f, (duck * 0.34f + 1.0f) - duck);
                amount /= denom;
            }
            const float delta = normalize_yaw(cmd->view_angles.y - g_state.base_angles.y) * kDegToRad;
            cmd->forward_move = std::cos(delta) * amount;
            cmd->side_move = std::sin(delta) * amount;
            cmd_modified = true;
        }
    }

    if (send_packet || !g_state.has_fake_angles) {
        g_state.fake_angles = out_fake_angles;
        g_state.has_fake_angles = true;
    }
    return cmd_modified;
}

void on_post_create_move(const core::Vec3& final_angles, bool send_packet,
                         bool aa_applied) noexcept {
    if (!aa_applied) {
        g_state.has_base_angles = false;
        return;
    }
    const core::Vec3 preview = g_state.has_base_angles ? g_state.base_angles : final_angles;
    if (send_packet || !g_state.has_tp_angles) {
        g_state.tp_angles = preview;
        g_state.has_tp_angles = true;
    }
    if (send_packet) {
        ++g_state.jitter_step;
        g_state.latched_rand_unit = next_rand_unit();
        if (g_state.builder_state != 0) {
            ++g_state.builder_delay_counter;
            if (g_state.builder_delay_counter >= static_cast<std::uint32_t>(std::max(1, g_state.builder_delay_current))) {
                g_state.builder_delay_counter = 0;
                ++g_state.builder_phase;
                const std::int32_t min_delay = g_state.builder_delay_range
                    ? std::min(g_state.builder_delay_from, g_state.builder_delay_to) : 1;
                const std::int32_t max_delay = g_state.builder_delay_range
                    ? std::max(g_state.builder_delay_from, g_state.builder_delay_to) : g_state.builder_delay;
                if (g_state.builder_delay_mode == 1) {
                    const float span = static_cast<float>(std::max(0, max_delay - min_delay + 1));
                    g_state.builder_delay_current = min_delay + static_cast<std::int32_t>(next_rand_unit() * span);
                } else if (g_state.builder_delay_mode == 2 && max_delay > min_delay) {
                    g_state.builder_delay_current += g_state.builder_delay_direction;
                    if (g_state.builder_delay_current >= max_delay) {
                        g_state.builder_delay_current = max_delay;
                        g_state.builder_delay_direction = -1;
                    } else if (g_state.builder_delay_current <= min_delay) {
                        g_state.builder_delay_current = min_delay;
                        g_state.builder_delay_direction = 1;
                    }
                } else if (g_state.builder_delay_range) {
                    g_state.builder_delay_current = (g_state.builder_phase & 1u)
                        ? g_state.builder_delay_to : g_state.builder_delay_from;
                } else {
                    g_state.builder_delay_current = max_delay;
                }
            }
        }
    }
    g_state.prev_send_packet = send_packet;
}

bool get_thirdperson_angles(core::Vec3& out_angles) noexcept {
    if (!g_state.has_tp_angles) {
        return false;
    }
    out_angles = g_state.tp_angles;
    return true;
}

bool get_fake_angles(core::Vec3& out_angles) noexcept {
    if (!g_state.has_fake_angles) {
        return false;
    }
    out_angles = g_state.fake_angles;
    return true;
}

std::int32_t get_desync_side() noexcept {
    return g_state.desync_side;
}

std::int32_t get_manual_direction() noexcept {
    return static_cast<std::int32_t>(g_state.manual_dir);
}

} // namespace primordial::anti_aim
