#include "primordial/rage/aimbot.hpp"

#include "primordial/engine/exploits.hpp"
#include "primordial/lagcomp/lagcomp.hpp"
#include "primordial/rage/autowall.hpp"
#include "primordial/rage/hitchance.hpp"
#include "primordial/rage/hitscan.hpp"
#include "primordial/resolver/resolver.hpp"
#include "primordial/ui/menu_bootstrap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace primordial::rage::aimbot {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr std::int32_t kInAttack = (1 << 0);
constexpr std::int32_t kInAttack2 = (1 << 11);
constexpr std::int16_t kItemDeagle = 1;
constexpr std::int16_t kItemAwp = 9;
constexpr std::int16_t kItemG3sg1 = 11;
constexpr std::int16_t kItemTaser = 31;
constexpr std::int16_t kItemScar20 = 38;
constexpr std::int16_t kItemSsg08 = 40;
constexpr std::int16_t kItemRevolver = 64;

bool g_fired_this_tick = false;
float g_revolver_cock_time = 0.0f;
float g_last_autoscope_time = -10.0f;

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

[[nodiscard]] core::Vec3 normalize_angles(core::Vec3 ang) noexcept {
    ang.x = std::clamp(normalize_yaw(ang.x), -89.0f, 89.0f);
    ang.y = normalize_yaw(ang.y);
    ang.z = 0.0f;
    return ang;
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

[[nodiscard]] float angle_fov(const core::Vec3& view, const core::Vec3& target) noexcept {
    const float dp = normalize_yaw(target.x - view.x);
    const float dy = normalize_yaw(target.y - view.y);
    return std::sqrt(dp * dp + dy * dy);
}

[[nodiscard]] float dist_3d(const core::Vec3& a, const core::Vec3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

[[nodiscard]] bool is_pistol_id(std::int16_t id) noexcept {
    switch (id) {
    case 2:  // elite
    case 3:  // fiveseven
    case 4:  // glock
    case 30: // tec9
    case 32: // hkp2000
    case 36: // p250
    case 61: // usp_silencer
    case 63: // cz75a
        return true;
    default:
        return false;
    }
}

[[nodiscard]] bool is_sniper_prefix(std::string_view pfx) noexcept {
    return pfx == "auto" || pfx == "scout" || pfx == "awp";
}

[[nodiscard]] hitscan::HitscanConfig build_hitscan_config(
    const AimbotContext& ctx, const char* pfx, bool is_zeus,
    const lagcomp::LagRecord& rec) noexcept {
    hitscan::HitscanConfig cfg{};
    const std::string p(pfx);

    cfg.shoot_through_walls = ui::cfg_bool("k5");
    cfg.min_damage = ui::cfg_float(p + "_dmg", 25.0f);
    if (ui::cfg_key_active(p + "_odmgk")) {
        cfg.min_damage = ui::cfg_float(p + "_odmg", cfg.min_damage);
    }
    if (cfg.min_damage >= 100.5f) {
        cfg.force_lethal = true;
    }
    if (ui::cfg_key_active(p + "_lsk")) {
        cfg.force_lethal = true;
    }

    cfg.autowall_damage =
        ui::cfg_bool(p + "_oaw") ? ui::cfg_float(p + "_aw", cfg.min_damage) : cfg.min_damage;
    cfg.scale_damage_hp = ui::cfg_bool(p + "_sc");

    cfg.hitchance = is_zeus ? ui::cfg_float("k15", 50.0f) : ui::cfg_float(p + "_hc", 50.0f);
    if (!is_zeus && is_sniper_prefix(p) && !ctx.local.is_scoped(*ctx.netvars)) {
        const float noscope_hc = ui::cfg_float(p + "_nhc", 0.0f);
        if (noscope_hc > 0.0f) {
            cfg.hitchance = noscope_hc;
        }
    }
    if (!is_zeus && p != "scout" && p != "awp" && engine::exploits::get_desired_shift() > 0 &&
        engine::exploits::get_charged_ticks() > 0) {
        const float dt_hc = ui::cfg_float(p + "_dhc", 0.0f);
        if (dt_hc > 0.0f) {
            cfg.hitchance = dt_hc;
        }
    }
    if (!is_zeus && ui::cfg_key_active(p + "_ohck")) {
        cfg.hitchance = ui::cfg_float(p + "_ohc", cfg.hitchance);
    }
    cfg.dynamic_hitchance = ui::cfg_bool(p + "_dyhc");

    const bool ovr_hb = ui::cfg_key_active(p + "_ohbk");
    for (std::size_t i = 0; i < 6; ++i) {
        cfg.hitboxes[i] =
            is_zeus ? (i == 1 || i == 3) : ui::cfg_multi(ovr_hb ? (p + "_ohb") : (p + "_hb"), i);
        cfg.multipoints[i] = ui::cfg_multi(p + "_mp", i);
        cfg.prefer_hitboxes[i] = ui::cfg_multi(p + "_phb", i);
        cfg.safe_hitboxes[i] = ui::cfg_multi(p + "_shb", i);
    }

    if (ui::cfg_bool(p + "_omp")) {
        cfg.head_multipoint_scale = ui::cfg_float(p + "_hms", 70.0f);
        cfg.body_multipoint_scale = ui::cfg_float(p + "_bms", 70.0f);
    }
    cfg.ignore_limbs_moving = ui::cfg_bool(p + "_il");
    cfg.strict_safepoint = (ui::cfg_index(p + "_sp", 0) == 1);
    cfg.force_safepoint = ui::cfg_key_active(p + "_ospk");
    cfg.force_body_lean_safepoint = ui::cfg_key_active(p + "_oblk");

    // Force safepoint states: In Air (0), Jitter (1), Unresolved, On Enemy Shot.
    if ((rec.flags & 1) == 0 && ui::cfg_multi(p + "_fsp", 0)) {
        cfg.force_safepoint = true;
    }
    if (rec.is_jittering && ui::cfg_multi(p + "_fsp", 1)) {
        cfg.force_safepoint = true;
    }

    return cfg;
}

struct TargetCandidate {
    lagcomp::PlayerEntry* entry{nullptr};
    float sort_metric{0.0f};
};

[[nodiscard]] bool process_knifebot(const AimbotContext& ctx, sdk::UserCmd* cmd,
                                    const core::Vec3& eye_pos) noexcept {
    if (!ui::cfg_bool("k16") || !ctx.can_fire) {
        return false;
    }

    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);
    float best_dist = 74.0f;
    const lagcomp::LagRecord* best_rec = nullptr;
    core::Vec3 best_pt{};
    bool best_backstab = false;
    std::int32_t best_hp = 100;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        lagcomp::PlayerEntry* entry = lagcomp::get_entry(i);
        if (!entry || !entry->valid_for_aimbot || entry->records.empty()) {
            continue;
        }
        std::vector<lagcomp::LagRecord*> valid;
        lagcomp::collect_valid_records(i, valid);
        const lagcomp::LagRecord* rec = valid.empty() ? &entry->records.front() : valid.front();
        if (!rec || rec->dormant) {
            continue;
        }

        const core::Vec3 chest{rec->origin.x, rec->origin.y,
                               rec->origin.z + ((rec->flags & 2) ? 30.0f : 44.0f)};
        const float d = dist_3d(eye_pos, chest);
        if (d > best_dist) {
            continue;
        }
        if (!autowall::is_point_visible(ctx.local, eye_pos, chest, rec->player)) {
            continue;
        }

        // Check 2D backstab angle (attacker forward vs target eye forward > ~0.475).
        const float tgt_yaw_rad = rec->eye_angles.y * (kPi / 180.0f);
        const float dx = chest.x - eye_pos.x;
        const float dy = chest.y - eye_pos.y;
        const float len2d = std::sqrt(dx * dx + dy * dy);
        bool backstab = false;
        if (len2d > 1e-3f) {
            const float to_x = dx / len2d;
            const float to_y = dy / len2d;
            const float fwd_x = std::cos(tgt_yaw_rad);
            const float fwd_y = std::sin(tgt_yaw_rad);
            backstab = (to_x * fwd_x + to_y * fwd_y) > 0.475f;
        }

        best_dist = d;
        best_rec = rec;
        best_pt = chest;
        best_backstab = backstab;
        best_hp = rec->player.health(*ctx.netvars);
    }

    if (!best_rec) {
        return false;
    }

    std::int32_t atk_btn = 0;
    if (best_backstab && best_dist <= 54.0f) {
        atk_btn = kInAttack2;
    } else if (best_hp <= 34 && best_dist <= 68.0f) {
        atk_btn = kInAttack;
    } else if (best_dist <= 54.0f) {
        atk_btn = kInAttack2;
    } else if (best_dist <= 68.0f && best_hp <= 40) {
        atk_btn = kInAttack;
    } else {
        return false;
    }

    const core::Vec3 ang = normalize_angles(calc_angle(eye_pos, best_pt));
    cmd->view_angles = ang;
    if (!ui::cfg_bool("k4") && ctx.eng) {
        const_cast<engine::EngineClient*>(ctx.eng)->set_view_angles(ang);
    }
    cmd->buttons |= atk_btn;
    if (!best_rec->extrapolated) {
        const std::int32_t bt_tick = lagcomp::get_record_tick_count(*best_rec);
        if (bt_tick > 0) {
            cmd->tick_count = bt_tick;
        }
    }
    g_fired_this_tick = true;
    return true;
}

[[nodiscard]] bool process_dormant_aimbot(const AimbotContext& ctx, sdk::UserCmd* cmd,
                                          const core::Vec3& eye_pos, const std::string& pfx,
                                          bool autostop_en, bool local_on_ground,
                                          bool stop_crouch, bool& out_should_autostop,
                                          bool& out_stop_crouch) noexcept {
    if (!ui::cfg_key_active("k18") || pfx == "zeus") {
        return false;
    }
    const sdk::GlobalVarsBase* globals = ctx.prediction ? ctx.prediction->globals() : nullptr;
    const float cur_time = globals ? globals->cur_time : 0.0f;
    const float max_dormant_ms = ui::cfg_float("k19", 501.0f);
    const std::int32_t max_misses =
        static_cast<std::int32_t>(std::lround(ui::cfg_float("k20", 11.0f)));
    const float max_fov = ui::cfg_float(pfx + "_fov", 180.0f);

    const bool ovr_dmg = ui::cfg_key_active(pfx + "_odmgk");
    float min_dmg = ui::cfg_float(ovr_dmg ? (pfx + "_odmg") : (pfx + "_dmg"), 40.0f);
    if (ui::cfg_key_active(pfx + "_lsk")) {
        min_dmg = 100.0f;
    }

    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);
    float best_dmg = 0.0f;
    core::Vec3 best_pt{};
    lagcomp::PlayerEntry* best_entry = nullptr;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        lagcomp::PlayerEntry* entry = lagcomp::get_entry(i);
        if (!entry || !entry->has_dormant_data || !entry->player.valid() ||
            !entry->player.dormant()) {
            continue;
        }
        const std::int32_t hp = entry->player.health(*ctx.netvars);
        if (hp <= 0) {
            continue;
        }
        if (max_misses < 11 && entry->misses >= max_misses) {
            continue;
        }
        const float elapsed_ms = std::max(0.0f, (cur_time - entry->last_active_time) * 1000.0f);
        if (max_dormant_ms < 500.5f && elapsed_ms > max_dormant_ms) {
            continue;
        }

        const core::Vec3 chest{entry->last_dormant_origin.x, entry->last_dormant_origin.y,
                               entry->last_dormant_origin.z + 44.0f};
        const core::Vec3 ang = calc_angle(eye_pos, chest);
        if (angle_fov(ctx.camera_angles, ang) > max_fov) {
            continue;
        }

        const float dmg = autowall::trace_bullet_dormant(
            ctx.local, ctx.active_weapon, ctx.weapon_info, eye_pos, chest, entry->player, 2);
        const float req_dmg = (min_dmg > 100.0f) ? (static_cast<float>(hp) + (min_dmg - 100.0f))
                                                 : std::min(min_dmg, static_cast<float>(hp));
        if (dmg >= req_dmg && dmg > best_dmg) {
            best_dmg = dmg;
            best_pt = chest;
            best_entry = entry;
        }
    }

    if (!best_entry) {
        return false;
    }

    if (autostop_en && local_on_ground) {
        out_should_autostop = true;
        out_stop_crouch = stop_crouch;
    }
    if (!ctx.can_fire) {
        return false;
    }
    // Guard against mid-air / high-inaccuracy dormant spam shots.
    if (hitchance::get_weapon_inaccuracy(ctx.active_weapon) > 0.045f) {
        return false;
    }

    const bool autofire = ui::cfg_bool("k3");
    const bool manual_fire = (cmd->buttons & kInAttack) != 0;
    if (!autofire && !manual_fire) {
        return false;
    }

    const float recoil_scale =
        ctx.cvars ? ctx.cvars->get_float("weapon_recoil_scale", 2.0f) : 2.0f;
    const core::Vec3 punch = ctx.local.aim_punch(*ctx.netvars);
    const core::Vec3 ang = normalize_angles(calc_angle(eye_pos, best_pt));
    const core::Vec3 final_angles = normalize_angles({
        ang.x - punch.x * recoil_scale,
        ang.y - punch.y * recoil_scale,
        0.0f,
    });

    cmd->view_angles = final_angles;
    if (!ui::cfg_bool("k4") && ctx.eng) {
        const_cast<engine::EngineClient*>(ctx.eng)->set_view_angles(final_angles);
    }
    cmd->buttons |= kInAttack;
    resolver::register_fired_shot(best_entry->index, 0, cur_time, best_pt, 2);
    g_fired_this_tick = true;
    return true;
}

} // namespace

const char* weapon_config_prefix(std::int16_t item_def_index) noexcept {
    switch (item_def_index) {
    case kItemScar20:
    case kItemG3sg1:
        return "auto";
    case kItemSsg08:
        return "scout";
    case kItemAwp:
        return "awp";
    case kItemDeagle:
        return "deagle";
    case kItemRevolver:
        return "r8";
    case kItemTaser:
        return "zeus";
    default:
        return is_pistol_id(item_def_index) ? "rpistol" : "rother";
    }
}

void reset_state() noexcept {
    g_fired_this_tick = false;
    g_revolver_cock_time = 0.0f;
    g_last_autoscope_time = -10.0f;
}

bool did_fire_shot() noexcept {
    return g_fired_this_tick;
}

bool process_create_move(const AimbotContext& ctx, sdk::UserCmd* cmd,
                         bool& out_should_autostop, bool& out_stop_crouch) noexcept {
    g_fired_this_tick = false;
    out_should_autostop = false;
    out_stop_crouch = false;

    if (!cmd || !ctx.eng || !ctx.netvars || !ctx.prediction || !ctx.local.valid() ||
        !ctx.active_weapon.valid() || !ctx.weapon_info) {
        return false;
    }

    if (!ui::cfg_key_active("k2")) {
        return false;
    }

    const std::int32_t wpn_type = engine::EnginePrediction::weapon_type(ctx.weapon_info);
    const std::int16_t item_id = ctx.active_weapon.item_definition_index(*ctx.netvars);
    // Skip C4 (7) and grenades (9); handle knives (0) when Knifebot is enabled.
    if (wpn_type == 7 || wpn_type == 9) {
        return false;
    }

    const core::Vec3 local_orig_k = ctx.local.origin(*ctx.netvars);
    const core::Vec3 view_off_k = ctx.local.view_offset(*ctx.netvars);
    const core::Vec3 eye_pos_k{
        local_orig_k.x + view_off_k.x,
        local_orig_k.y + view_off_k.y,
        local_orig_k.z + view_off_k.z,
    };
    if (wpn_type == 0) {
        return process_knifebot(ctx, cmd, eye_pos_k);
    }

    const bool is_zeus = (item_id == kItemTaser);
    const char* pfx = weapon_config_prefix(item_id);
    const std::string p(pfx);

    // Handle R8 Revolver auto-cock when ragebot is active.
    if (item_id == kItemRevolver && ctx.active_weapon.clip1(*ctx.netvars) > 0) {
        const sdk::GlobalVarsBase* globals = ctx.prediction->globals();
        const float server_time =
            globals ? static_cast<float>(ctx.local.tick_base(*ctx.netvars)) * globals->interval_per_tick
                    : 0.0f;
        if ((cmd->buttons & kInAttack) == 0 && (cmd->buttons & kInAttack2) == 0) {
            if (g_revolver_cock_time <= 0.0f || server_time < g_revolver_cock_time) {
                if (server_time >= g_revolver_cock_time - 0.2f) {
                    cmd->buttons |= kInAttack;
                } else {
                    g_revolver_cock_time = server_time + 0.234375f;
                }
            }
        }
    } else {
        g_revolver_cock_time = 0.0f;
    }

    const core::Vec3 local_orig = ctx.local.origin(*ctx.netvars);
    const core::Vec3 view_off = ctx.local.view_offset(*ctx.netvars);
    const core::Vec3 eye_pos{
        local_orig.x + view_off.x,
        local_orig.y + view_off.y,
        local_orig.z + view_off.z,
    };

    const float max_fov = ui::cfg_float(p + "_fov", 180.0f);
    const std::size_t target_mode = ui::cfg_index(p + "_ts", 0); // 0=Crosshair, 1=Distance, 2=Health
    const std::int32_t max_clients = std::clamp(ctx.eng->get_max_clients(), 1, 64);

    std::vector<TargetCandidate> targets;
    targets.reserve(16);

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        lagcomp::PlayerEntry* entry = lagcomp::get_entry(i);
        if (!entry || !entry->valid_for_aimbot || entry->records.empty()) {
            continue;
        }
        const auto& latest = entry->records.front();
        const core::Vec3 ang_to = calc_angle(eye_pos, latest.origin);
        const float fov = angle_fov(ctx.camera_angles, ang_to);
        if (fov > max_fov) {
            continue;
        }
        const float dist = dist_3d(eye_pos, latest.origin);
        if (is_zeus && dist > 183.0f) {
            continue;
        }

        float metric = fov;
        if (target_mode == 1) {
            metric = dist;
        } else if (target_mode == 2) {
            metric = static_cast<float>(entry->player.health(*ctx.netvars));
        }
        targets.push_back({entry, metric});
    }

    if (targets.empty()) {
        const bool autostop_en_d = !is_zeus && ui::cfg_bool(p + "_ast");
        const bool stop_crouch_d = autostop_en_d && ui::cfg_multi(p + "_opt", 5);
        const bool on_ground_d = (ctx.local.flags(*ctx.netvars) & 1) != 0;
        return process_dormant_aimbot(ctx, cmd, eye_pos, p, autostop_en_d, on_ground_d,
                                      stop_crouch_d, out_should_autostop, out_stop_crouch);
    }

    std::sort(targets.begin(), targets.end(),
              [](const TargetCandidate& a, const TargetCandidate& b) noexcept {
                  return a.sort_metric < b.sort_metric;
              });

    const bool autostop_en = !is_zeus && ui::cfg_bool(p + "_ast");
    const bool stop_early = autostop_en && ui::cfg_multi(p + "_opt", 2);
    const bool stop_between_shots = autostop_en && ui::cfg_multi(p + "_opt", 1);
    const bool stop_in_air = autostop_en && ui::cfg_multi(p + "_opt", 6);
    const bool stop_crouch = autostop_en && ui::cfg_multi(p + "_opt", 5);
    const bool local_on_ground = (ctx.local.flags(*ctx.netvars) & 1) != 0;

    const bool weapon_can_scope =
        !is_zeus && (is_sniper_prefix(p) || item_id == 8 || item_id == 39);
    const std::size_t autoscope_mode =
        weapon_can_scope ? ui::cfg_index(p + "_as", is_sniper_prefix(p) ? 1 : 0) : 0;
    const sdk::GlobalVarsBase* globals_scope = ctx.prediction->globals();
    const float scope_server_time =
        globals_scope
            ? static_cast<float>(ctx.local.tick_base(*ctx.netvars)) * globals_scope->interval_per_tick
            : 0.0f;
    const bool is_scoped_now =
        ctx.local.is_scoped(*ctx.netvars) || ctx.active_weapon.zoom_level(*ctx.netvars) > 0;
    const bool can_scope_now =
        !is_scoped_now && local_on_ground &&
        (scope_server_time < g_last_autoscope_time ||
         (scope_server_time - g_last_autoscope_time) >= 0.25f);

    if (autoscope_mode == 2 && !is_scoped_now && local_on_ground) {
        if (can_scope_now) {
            cmd->buttons |= kInAttack2;
            g_last_autoscope_time = scope_server_time;
        }
        if (autostop_en) {
            out_should_autostop = true;
            out_stop_crouch = stop_crouch;
        }
        return false;
    }

    if (!ctx.can_fire && !stop_between_shots) {
        return false;
    }

    hitscan::AimPoint best_point{};
    bool found_best = false;
    bool had_hitchance_fail_damage = false;
    std::vector<lagcomp::LagRecord*> records;
    lagcomp::LagRecord extrap_storage{};

    const std::size_t max_targets_scan = std::min<std::size_t>(targets.size(), 4);
    const bool force_pred = ui::cfg_bool("k26");
    for (std::size_t ti = 0; ti < max_targets_scan; ++ti) {
        lagcomp::PlayerEntry* entry = targets[ti].entry;
        lagcomp::collect_valid_records(entry->index, records);

        bool pushed_extrap = false;
        if (!entry->records.empty() &&
            ((records.empty() && entry->records.front().broke_lc) ||
             (force_pred && (entry->records.front().broke_lc ||
                             entry->records.front().choked_ticks >= 2)))) {
            if (lagcomp::extrapolate_record(*entry, entry->records.front(),
                                            std::max(1, entry->records.front().choked_ticks),
                                            extrap_storage)) {
                records.push_back(&extrap_storage);
                pushed_extrap = true;
            }
        }
        if (records.empty() && !entry->records.empty() && !entry->records.front().dormant &&
            entry->records.front().resolved_bones_valid) {
            records.push_back(&entry->records.front());
        }
        if (records.empty()) {
            continue;
        }

        // Scan newest + extrapolated/shot + oldest (up to 3 records per target for frame budget).
        std::vector<const lagcomp::LagRecord*> scan_list;
        scan_list.push_back(pushed_extrap ? records.back() : records.front());
        if (pushed_extrap && records.front() != records.back()) {
            scan_list.push_back(records.front());
        }
        for (const auto* r : records) {
            if (r != records.front() && r != records.back() && r->shot) {
                scan_list.push_back(r);
                break;
            }
        }
        if (records.size() > 1 && records.back() != records.front() && !pushed_extrap) {
            scan_list.push_back(records.back());
        }

        for (const auto* rec : scan_list) {
            const auto hcfg = build_hitscan_config(ctx, pfx, is_zeus, *rec);
            hitscan::AimPoint cand{};
            bool rec_had_dmg = false;
            if (hitscan::scan_record(ctx.local, ctx.active_weapon, ctx.weapon_info, *ctx.netvars,
                                     eye_pos, *rec, hcfg, cand, &rec_had_dmg)) {
                if (!found_best || cand.score > best_point.score) {
                    best_point = cand;
                    found_best = true;
                }
            } else if (rec_had_dmg) {
                had_hitchance_fail_damage = true;
            }
        }
        if (found_best) {
            break;
        }
    }

    if (!found_best || !best_point.record) {
        if (autoscope_mode == 1 && can_scope_now && !had_hitchance_fail_damage &&
            !targets.empty() && !targets.front().entry->records.empty()) {
            const auto& latest = targets.front().entry->records.front();
            const auto hcfg = build_hitscan_config(ctx, pfx, is_zeus, latest);
            const float tgt_hp =
                static_cast<float>(std::max(1, latest.player.health(*ctx.netvars)));
            const float req_dmg =
                hcfg.force_lethal
                    ? tgt_hp
                    : (hcfg.scale_damage_hp ? std::min(hcfg.min_damage, tgt_hp)
                                            : hcfg.min_damage);
            const core::Vec3 body_pt{
                latest.origin.x,
                latest.origin.y,
                latest.origin.z + ((latest.flags & 2) ? 32.0f : 46.0f),
            };
            const core::Vec3 head_pt{
                latest.origin.x,
                latest.origin.y,
                latest.origin.z + ((latest.flags & 2) ? 46.0f : 62.0f),
            };
            lagcomp::PlayerBackup bk{};
            lagcomp::backup_player(latest.player, bk);
            lagcomp::apply_record(latest, true);
            const bool body_vis =
                hcfg.shoot_through_walls ||
                autowall::is_point_visible(ctx.local, eye_pos, body_pt, latest.player);
            if (body_vis) {
                const auto fb = autowall::trace_bullet(ctx.local, ctx.active_weapon,
                                                       ctx.weapon_info, eye_pos, body_pt,
                                                       latest.player);
                if (fb.hit && fb.damage >= req_dmg) {
                    had_hitchance_fail_damage = true;
                }
            }
            if (!had_hitchance_fail_damage) {
                const bool head_vis =
                    hcfg.shoot_through_walls ||
                    autowall::is_point_visible(ctx.local, eye_pos, head_pt, latest.player);
                if (head_vis) {
                    const auto fh = autowall::trace_bullet(ctx.local, ctx.active_weapon,
                                                           ctx.weapon_info, eye_pos, head_pt,
                                                           latest.player);
                    if (fh.hit && fh.damage >= req_dmg) {
                        had_hitchance_fail_damage = true;
                    }
                }
            }
            lagcomp::restore_player(bk);
        }
        if (autoscope_mode == 1 && had_hitchance_fail_damage && can_scope_now) {
            cmd->buttons |= kInAttack2;
            g_last_autoscope_time = scope_server_time;
            if (autostop_en && (local_on_ground || stop_in_air)) {
                out_should_autostop = true;
                out_stop_crouch = stop_crouch;
            }
            return false;
        }
        if (stop_early && (local_on_ground || stop_in_air)) {
            // Check raw damage on first target's latest record for early autostop.
            const auto& latest = targets.front().entry->records.front();
            lagcomp::PlayerBackup bk{};
            lagcomp::backup_player(latest.player, bk);
            lagcomp::apply_record(latest, true);
            const auto fb = autowall::trace_bullet(ctx.local, ctx.active_weapon, ctx.weapon_info,
                                                   eye_pos, latest.origin, latest.player);
            lagcomp::restore_player(bk);
            if (fb.hit && fb.damage >= 5.0f) {
                out_should_autostop = true;
                out_stop_crouch = stop_crouch;
            }
        }
        return process_dormant_aimbot(ctx, cmd, eye_pos, p, autostop_en, local_on_ground,
                                      stop_crouch, out_should_autostop, out_stop_crouch);
    }

    if (autostop_en && (local_on_ground || stop_in_air)) {
        out_should_autostop = true;
        out_stop_crouch = stop_crouch;
    }

    if (!ctx.can_fire) {
        return false;
    }

    const bool autofire = ui::cfg_bool("k3");
    const bool manual_fire = (cmd->buttons & kInAttack) != 0;
    if (!autofire && !manual_fire) {
        return false;
    }

    // Apply recoil compensation and set command angles + backtrack tick_count.
    const float recoil_scale =
        ctx.cvars ? ctx.cvars->get_float("weapon_recoil_scale", 2.0f) : 2.0f;
    const core::Vec3 punch = ctx.local.aim_punch(*ctx.netvars);
    core::Vec3 final_angles{
        best_point.aim_angles.x - punch.x * recoil_scale,
        best_point.aim_angles.y - punch.y * recoil_scale,
        0.0f,
    };
    final_angles = normalize_angles(final_angles);

    cmd->view_angles = final_angles;
    if (!ui::cfg_bool("k4") && ctx.eng) {
        // Non-silent aim: update engine camera angles.
        const_cast<engine::EngineClient*>(ctx.eng)->set_view_angles(final_angles);
    }

    cmd->buttons |= kInAttack;
    if (!best_point.record->extrapolated && lagcomp::is_record_valid(*best_point.record)) {
        const std::int32_t bt_tick = lagcomp::get_record_tick_count(*best_point.record);
        if (bt_tick > 0) {
            cmd->tick_count = bt_tick;
        }
    }

    resolver::register_fired_shot(best_point.record->player_index,
                                  best_point.record->record_index,
                                  best_point.record->sim_time,
                                  best_point.point, best_point.hitgroup);
    g_fired_this_tick = true;
    return true;
}

} // namespace primordial::rage::aimbot
