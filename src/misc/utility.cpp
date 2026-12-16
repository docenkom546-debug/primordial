#include "primordial/misc/utility.hpp"
#include "primordial/engine/pattern_scan.hpp"
#include "primordial/ui/menu_bootstrap.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace primordial::misc {

namespace {

constexpr float kDegToRad = 0.01745329238474369f;
constexpr float kRadToDeg = 57.2957763671875f;

constexpr std::int32_t kInAttack = (1 << 0);
constexpr std::int32_t kInDuck = (1 << 2);
constexpr std::int32_t kInAttack2 = (1 << 11);
constexpr std::int32_t kInSpeed = (1 << 17);

constexpr std::int32_t kFlOnGround = (1 << 0);
constexpr std::int32_t kFlDucking = (1 << 1);

// Verified in client.dll CCSWeaponBaseGrenade::ThrowGrenade (0x1069B4E0: 34095115 = 0x0208400Bu)
// and Skeet esp/grenade_prediction_launch.cpp:97.
constexpr std::uint32_t kMaskGrenadeLaunch = 0x0208400Bu;

constexpr std::int32_t kWeaponTypeKnife = 0;
constexpr std::int32_t kWeaponTypePistol = 1;
constexpr std::int32_t kWeaponTypeC4 = 7;
constexpr std::int32_t kWeaponTypeGrenade = 9;

constexpr std::int32_t kFcvarDevelopmentOnly = (1 << 1);
constexpr std::int32_t kFcvarHidden = (1 << 4);
constexpr std::int32_t kHiddenCvarMask = kFcvarDevelopmentOnly | kFcvarHidden;

// Verified in engine.dll 1.38.8.1 (offset 0x8ceb0 / RVA 0x8dab0):
// void __fastcall SendClanTag(const char* tag, const char* name)
using SendClanTagFn = void(__fastcall*)(const char* tag, const char* name);

struct HiddenCvarBackup {
    void* base{nullptr};
    std::int32_t flags{0};
};

struct UtilityState {
    void** game_rules_ptr{nullptr};

    SendClanTagFn send_clantag{nullptr};
    bool clantag_was_enabled{false};
    int last_clantag_step{-1};

    bool hidden_cvars_unlocked{false};
    std::vector<HiddenCvarBackup> hidden_cvars{};

    bool console_filter_enabled{false};

    bool buybot_pending{false};
    bool buybot_bought_this_round{false};

    std::mutex grenade_mtx{};
    bool released_valid{false};
    sdk::UserCmd released_command{};
    std::int32_t released_tick_count{0};
    std::int32_t release_command_number{0};

    bool captured_valid{false};
    sdk::UserCmd captured_command{};
    core::Vec3 previous_origin{};
    core::Vec3 live_velocity{};
    core::Vec3 trajectory_velocity{};
    bool velocity_initialized{false};
    std::int32_t last_raw_tick_base{0};
    std::int32_t last_cmd_at_tick_base{0};

    bool fast_nade_armed{false};
};

UtilityState g_state{};

[[nodiscard]] bool is_grenade_def(std::int16_t def_idx) noexcept {
    return def_idx == 43 || def_idx == 44 || def_idx == 45 || def_idx == 46 || def_idx == 47 ||
           def_idx == 48 || def_idx == 68 || (def_idx >= 81 && def_idx <= 84);
}

void reset_grenade_state() noexcept {
    std::scoped_lock lock(g_state.grenade_mtx);
    g_state.released_valid = false;
    g_state.released_command = {};
    g_state.released_tick_count = 0;
    g_state.release_command_number = 0;
    g_state.captured_valid = false;
    g_state.captured_command = {};
    g_state.previous_origin = {};
    g_state.live_velocity = {};
    g_state.trajectory_velocity = {};
    g_state.velocity_initialized = false;
    g_state.last_raw_tick_base = 0;
    g_state.last_cmd_at_tick_base = 0;
    g_state.fast_nade_armed = false;
}

[[nodiscard]] bool is_knife_def(std::int16_t def_idx) noexcept {
    return def_idx == 42 || def_idx == 59 || def_idx >= 500;
}

[[nodiscard]] bool is_pistol_def(std::int16_t def_idx) noexcept {
    return def_idx == 1 || def_idx == 2 || def_idx == 3 || def_idx == 4 ||
           def_idx == 30 || def_idx == 32 || def_idx == 36 || def_idx == 61 ||
           def_idx == 63 || def_idx == 64;
}

[[nodiscard]] float normalize_yaw(float yaw) noexcept {
    while (yaw > 180.0f) {
        yaw -= 360.0f;
    }
    while (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

[[nodiscard]] void* get_mem_alloc() noexcept {
    const HMODULE tier0 = GetModuleHandleA("tier0.dll");
    if (!tier0) {
        return nullptr;
    }
    auto* ptr = reinterpret_cast<void**>(GetProcAddress(tier0, "g_pMemAlloc"));
    return ptr ? *ptr : nullptr;
}

void set_hidden_cvars(const engine::CvarManager& cvars, bool unlock) noexcept {
    if (unlock == g_state.hidden_cvars_unlocked) {
        return;
    }
    if (unlock) {
        void* raw_cvar = cvars.raw_interface();
        if (!raw_cvar) {
            return;
        }
        void** cvar_vt = *reinterpret_cast<void***>(raw_cvar);
        if (!cvar_vt || !cvar_vt[45]) {
            return;
        }
        // Verified in vstdlib.dll 1.38.8.1 (CCvar::vtable[45] = +0xB4 FactoryInternalIterator).
        using FactoryIterFn = void*(__thiscall*)(void*);
        void* iter = reinterpret_cast<FactoryIterFn>(cvar_vt[45])(raw_cvar);
        if (!iter) {
            return;
        }
        void** iter_vt = *reinterpret_cast<void***>(iter);
        if (iter_vt && iter_vt[0] && iter_vt[1] && iter_vt[2] && iter_vt[3]) {
            using SetFirstFn = void(__thiscall*)(void*);
            using NextFn = void(__thiscall*)(void*);
            using IsValidFn = bool(__thiscall*)(void*);
            using GetFn = void*(__thiscall*)(void*);

            const auto set_first = reinterpret_cast<SetFirstFn>(iter_vt[0]);
            const auto next = reinterpret_cast<NextFn>(iter_vt[1]);
            const auto is_valid = reinterpret_cast<IsValidFn>(iter_vt[2]);
            const auto get = reinterpret_cast<GetFn>(iter_vt[3]);

            g_state.hidden_cvars.clear();
            for (set_first(iter); is_valid(iter); next(iter)) {
                void* base = get(iter);
                if (!base) {
                    continue;
                }
                // ConCommandBase::m_nFlags verified at +0x14 in client.dll (0x1099E283).
                auto* flags_ptr =
                    reinterpret_cast<std::int32_t*>(reinterpret_cast<std::uint8_t*>(base) + 0x14);
                const std::int32_t flags = *flags_ptr;
                if ((flags & kHiddenCvarMask) != 0) {
                    g_state.hidden_cvars.push_back({base, flags});
                    *flags_ptr = flags & ~kHiddenCvarMask;
                }
            }
        }
        if (void* mem_alloc = get_mem_alloc()) {
            void** mem_vt = *reinterpret_cast<void***>(mem_alloc);
            if (mem_vt && mem_vt[5]) {
                using FreeFn = void(__thiscall*)(void*, void*);
                reinterpret_cast<FreeFn>(mem_vt[5])(mem_alloc, iter);
            }
        }
        g_state.hidden_cvars_unlocked = true;
    } else {
        for (const auto& entry : g_state.hidden_cvars) {
            if (!entry.base) {
                continue;
            }
            auto* flags_ptr = reinterpret_cast<std::int32_t*>(
                reinterpret_cast<std::uint8_t*>(entry.base) + 0x14);
            *flags_ptr = (*flags_ptr & ~kHiddenCvarMask) | (entry.flags & kHiddenCvarMask);
        }
        g_state.hidden_cvars.clear();
        g_state.hidden_cvars_unlocked = false;
    }
}

void set_console_filter(const engine::CvarManager& cvars, bool enable) noexcept {
    if (enable == g_state.console_filter_enabled) {
        return;
    }
    const engine::ConVar cv_enable = cvars.find_var("con_filter_enable");
    const engine::ConVar cv_text_out = cvars.find_var("con_filter_text_out");
    if (enable) {
        if (cv_enable.valid()) {
            cv_enable.set_value(1);
        }
        if (cv_text_out.valid()) {
            cv_text_out.set_value(" ");
        }
    } else {
        if (cv_enable.valid()) {
            cv_enable.set_value(0);
        }
        if (cv_text_out.valid()) {
            cv_text_out.set_value("");
        }
    }
    g_state.console_filter_enabled = enable;
}

void process_clantag(const UtilityContext& ctx) noexcept {
    if (!g_state.send_clantag || !ctx.eng || !ctx.prediction) {
        return;
    }
    const bool enabled = ui::cfg_bool("k576");
    if (!ctx.eng->is_in_game() || !ctx.eng->is_connected()) {
        g_state.last_clantag_step = -1;
        return;
    }
    if (!enabled) {
        if (g_state.clantag_was_enabled) {
            g_state.send_clantag("", "");
            g_state.clantag_was_enabled = false;
            g_state.last_clantag_step = -1;
        }
        return;
    }

    static constexpr const char* kClanFrames[] = {
        "              ",
        "  9           ",
        "  97          ",
        "  97!         ",
        "  97!#        ",
        "  97!#0       ",
        "  97!#02      ",
        "  97!#026     ",
        "  97!#0261    ",
        "  97!#0261@   ",
        "  97!#0261@|  ",
        "  p7!#0261@|  ",
        "  pr!#0261@|  ",
        "  pri#0261@|  ",
        "  prim0261@|  ",
        "  primo261@|  ",
        "  primor61@|  ",
        "  primord1@|  ",
        "  primordi@|  ",
        "  primordia|  ",
        "  primordial  ",
        "  primordial  ",
        "  primordial  ",
        "  primordial  ",
        "  primordial  ",
        "  primordial  ",
        "  primordial  ",
        "  primordia|  ",
        "  primordi@|  ",
        "  primord1@|  ",
        "  primor61@|  ",
        "  primo261@|  ",
        "  prim0261@|  ",
        "  pri#0261@|  ",
        "  pr!#0261@|  ",
        "  p7!#0261@|  ",
        "  97!#0261@|  ",
        "   7!#0261@|  ",
        "    !#0261@|  ",
        "     #0261@|  ",
        "      0261@|  ",
        "       261@|  ",
        "        61@|  ",
        "         1@|  ",
        "          @|  ",
        "           |  ",
        "              ",
    };
    constexpr int kFrameCount = static_cast<int>(sizeof(kClanFrames) / sizeof(kClanFrames[0]));

    const auto* globals = ctx.prediction->globals();
    const float interval =
        (globals && globals->interval_per_tick > 0.0f) ? globals->interval_per_tick : (1.0f / 64.0f);
    const int period = std::max(1, static_cast<int>(0.33f / interval + 0.5f));
    const int tick = globals ? globals->tick_count : 0;
    const int step = (tick / period) % kFrameCount;
    const int safe_step = (step < 0) ? (step + kFrameCount) : step;
    if (safe_step != g_state.last_clantag_step || !g_state.clantag_was_enabled) {
        g_state.send_clantag(kClanFrames[safe_step], "primordial");
        g_state.last_clantag_step = safe_step;
        g_state.clantag_was_enabled = true;
    }
}

void process_auto_pistol(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!ui::cfg_bool("k582") || !ctx.weapon_info || !ctx.prediction || !ctx.netvars) {
        return;
    }
    const std::int32_t wtype = engine::EnginePrediction::weapon_type(ctx.weapon_info);
    if (wtype != kWeaponTypePistol) {
        return;
    }
    const std::int16_t def_idx = ctx.active_weapon.item_definition_index(*ctx.netvars);
    // CZ75-Auto (63) is full-auto and R8 Revolver (64) uses continuous hammer-cocking.
    if (def_idx == 63 || def_idx == 64) {
        return;
    }
    const auto* globals = ctx.prediction->globals();
    if (!globals) {
        return;
    }
    const float cur_time = static_cast<float>(ctx.local.tick_base(*ctx.netvars)) *
                           globals->interval_per_tick;
    if ((cmd->buttons & kInAttack) != 0 &&
        (ctx.active_weapon.next_primary_attack(*ctx.netvars) > cur_time ||
         ctx.local.next_attack(*ctx.netvars) > cur_time)) {
        cmd->buttons &= ~kInAttack;
    }
}

[[nodiscard]] std::int32_t find_weapon_entindex(const UtilityContext& ctx,
                                                std::int16_t target_def) noexcept {
    if (!ctx.eng || !ctx.netvars) {
        return -1;
    }
    const std::int32_t off_my_wpns = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_BaseCombatCharacter"), engine::fnv1a_str("m_hMyWeapons"));
    if (off_my_wpns <= 0) {
        return -1;
    }
    const auto* handles = reinterpret_cast<const std::uint32_t*>(
        reinterpret_cast<const std::uint8_t*>(ctx.local.raw()) + off_my_wpns);
    for (int slot = 0; slot < 48; ++slot) {
        if (handles[slot] == 0xFFFFFFFFu || handles[slot] == 0u) {
            break;
        }
        const sdk::WeaponEntity wpn(ctx.eng->get_client_entity_from_handle(handles[slot]));
        if (!wpn.valid()) {
            continue;
        }
        if (wpn.item_definition_index(*ctx.netvars) == target_def) {
            return wpn.entindex();
        }
    }
    return -1;
}

[[nodiscard]] std::int32_t find_fast_switch_entindex(const UtilityContext& ctx,
                                                     std::int32_t exclude_idx) noexcept {
    if (!ctx.eng || !ctx.netvars) {
        return -1;
    }
    const std::int32_t off_my_wpns = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_BaseCombatCharacter"), engine::fnv1a_str("m_hMyWeapons"));
    if (off_my_wpns <= 0) {
        return -1;
    }
    const auto* handles = reinterpret_cast<const std::uint32_t*>(
        reinterpret_cast<const std::uint8_t*>(ctx.local.raw()) + off_my_wpns);

    std::int32_t primary_idx = -1;
    std::int32_t pistol_idx = -1;
    std::int32_t knife_idx = -1;

    for (int slot = 0; slot < 48; ++slot) {
        if (handles[slot] == 0xFFFFFFFFu || handles[slot] == 0u) {
            break;
        }
        const sdk::WeaponEntity wpn(ctx.eng->get_client_entity_from_handle(handles[slot]));
        if (!wpn.valid()) {
            continue;
        }
        const std::int32_t idx = wpn.entindex();
        if (idx <= 0 || idx == exclude_idx) {
            continue;
        }
        const std::int16_t wid = wpn.item_definition_index(*ctx.netvars);
        if (is_grenade_def(wid) || wid == 49) { // C4 = 49
            continue;
        }
        if (is_knife_def(wid)) {
            if (knife_idx < 0) {
                knife_idx = idx;
            }
        } else if (is_pistol_def(wid)) {
            if (pistol_idx < 0) {
                pistol_idx = idx;
            }
        } else if (wid > 0 && wid != 31) { // Primary (exclude Zeus x27 = 31)
            if (primary_idx < 0) {
                primary_idx = idx;
            }
        } else {
            const void* winfo = ctx.prediction ? ctx.prediction->get_weapon_info(wid) : nullptr;
            const std::int32_t wt = winfo ? engine::EnginePrediction::weapon_type(winfo) : -1;
            if (wt != kWeaponTypeC4 && wt != kWeaponTypeGrenade && wt != kWeaponTypeKnife &&
                wt != kWeaponTypePistol && primary_idx < 0) {
                primary_idx = idx;
            }
        }
    }

    if (primary_idx > 0) {
        return primary_idx;
    }
    if (pistol_idx > 0) {
        return pistol_idx;
    }
    return knife_idx;
}

[[nodiscard]] std::int32_t after_throw_tick(float time, float interval) noexcept {
    if (interval <= 0.0001f) {
        return 0;
    }
    const auto tick = static_cast<std::int32_t>(time / interval + 0.5f);
    return (time < static_cast<float>(tick) * interval) ? tick : (tick + 1);
}

void process_fast_nade(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!ui::cfg_bool("k577") || !ctx.netvars || !ctx.prediction) {
        g_state.fast_nade_armed = false;
        return;
    }
    const std::int16_t def_idx = ctx.active_weapon.item_definition_index(*ctx.netvars);
    if (!is_grenade_def(def_idx)) {
        g_state.fast_nade_armed = false;
        return;
    }
    const auto* globals = ctx.prediction->globals();
    if (!globals) {
        return;
    }
    const bool pin = ctx.active_weapon.pin_pulled(*ctx.netvars);
    const float throw_t = ctx.active_weapon.throw_time(*ctx.netvars);
    if (pin || throw_t > 0.0f) {
        g_state.fast_nade_armed = true;
    }
    if (!g_state.fast_nade_armed || pin) {
        return;
    }

    const bool ready_to_switch =
        (throw_t > 0.0f)
            ? (ctx.local.tick_base(*ctx.netvars) >
               after_throw_tick(throw_t, globals->interval_per_tick))
            : ctx.active_weapon.redraw(*ctx.netvars);
    if (ready_to_switch) {
        const std::int32_t next_idx =
            find_fast_switch_entindex(ctx, ctx.active_weapon.entindex());
        if (next_idx > 0) {
            cmd->weapon_select = next_idx;
            cmd->weapon_subtype = 0;
            g_state.fast_nade_armed = false;
        }
    }
}

[[nodiscard]] bool find_closest_inferno_flame(const UtilityContext& ctx,
                                              const core::Vec3& eye_pos, float max_dist,
                                              core::Vec3& out_flame) noexcept {
    if (!ctx.eng || !ctx.netvars) {
        return false;
    }
    const std::int32_t off_count = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_fireCount"));
    const std::int32_t off_burning = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_bFireIsBurning"));
    const std::int32_t off_dx = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_fireXDelta"));
    const std::int32_t off_dy = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_fireYDelta"));
    const std::int32_t off_dz = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_fireZDelta"));
    if (off_count <= 0 || off_burning <= 0 || off_dx <= 0 || off_dy <= 0 || off_dz <= 0) {
        return false;
    }

    float best_dist_sq = max_dist * max_dist;
    bool found = false;
    const std::int32_t max_ent = ctx.eng->get_highest_entity_index();

    for (std::int32_t i = 1; i <= max_ent; ++i) {
        const sdk::PlayerEntity ent(ctx.eng->get_client_entity(i));
        if (!ent.valid()) {
            continue;
        }
        const engine::ClientClass* cc = ent.client_class();
        if (!cc || !cc->network_name || std::strcmp(cc->network_name, "CInferno") != 0) {
            continue;
        }
        const auto* base = reinterpret_cast<const std::uint8_t*>(ent.raw());
        const std::int32_t count =
            std::clamp(*reinterpret_cast<const std::int32_t*>(base + off_count), 0, 64);
        if (count <= 0) {
            continue;
        }
        const core::Vec3 origin = ent.origin(*ctx.netvars);
        const auto* burning = reinterpret_cast<const std::uint8_t*>(base + off_burning);
        const auto* dx = reinterpret_cast<const std::int32_t*>(base + off_dx);
        const auto* dy = reinterpret_cast<const std::int32_t*>(base + off_dy);
        const auto* dz = reinterpret_cast<const std::int32_t*>(base + off_dz);

        core::Vec3 sum{};
        int active_cells = 0;
        core::Vec3 closest_cell{};
        float cell_best_sq = best_dist_sq;

        for (int k = 0; k < count; ++k) {
            if (!burning[k]) {
                continue;
            }
            const core::Vec3 cell{
                origin.x + static_cast<float>(dx[k]),
                origin.y + static_cast<float>(dy[k]),
                origin.z + static_cast<float>(dz[k]),
            };
            sum.x += cell.x;
            sum.y += cell.y;
            sum.z += cell.z;
            ++active_cells;

            const float ddx = cell.x - eye_pos.x;
            const float ddy = cell.y - eye_pos.y;
            const float ddz = cell.z - eye_pos.z;
            const float dsq = ddx * ddx + ddy * ddy + ddz * ddz;
            if (dsq < cell_best_sq) {
                cell_best_sq = dsq;
                closest_cell = cell;
            }
        }

        if (active_cells > 0) {
            // Aim toward the inferno centroid when within throw reach so the smoke extinguishes the full fire.
            const core::Vec3 centroid{
                sum.x / static_cast<float>(active_cells),
                sum.y / static_cast<float>(active_cells),
                sum.z / static_cast<float>(active_cells),
            };
            const float cdx = centroid.x - eye_pos.x;
            const float cdy = centroid.y - eye_pos.y;
            const float cdz = centroid.z - eye_pos.z;
            const float c_dsq = cdx * cdx + cdy * cdy + cdz * cdz;
            if (c_dsq < best_dist_sq) {
                best_dist_sq = c_dsq;
                out_flame = centroid;
                found = true;
            } else if (cell_best_sq < best_dist_sq) {
                best_dist_sq = cell_best_sq;
                out_flame = closest_cell;
                found = true;
            }
        }
    }
    return found;
}

[[nodiscard]] bool process_fire_extinguisher(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!ui::cfg_key_active("k585") || !ctx.netvars || !ctx.prediction) {
        return false;
    }
    const std::int32_t smoke_idx = find_weapon_entindex(ctx, 45);
    if (smoke_idx <= 0) {
        return false;
    }
    const core::Vec3 eye_pos = [&]() noexcept {
        const core::Vec3 o = ctx.local.origin(*ctx.netvars);
        const core::Vec3 vo = ctx.local.view_offset(*ctx.netvars);
        return core::Vec3{o.x + vo.x, o.y + vo.y, o.z + vo.z};
    }();
    core::Vec3 target_flame{};
    if (!find_closest_inferno_flame(ctx, eye_pos, 900.0f, target_flame)) {
        return false;
    }

    const std::int16_t active_def = ctx.active_weapon.item_definition_index(*ctx.netvars);
    if (active_def != 45) {
        cmd->weapon_select = smoke_idx;
        cmd->weapon_subtype = 0;
        return true;
    }

    const float dx = target_flame.x - eye_pos.x;
    const float dy = target_flame.y - eye_pos.y;
    const float dz = target_flame.z - eye_pos.z;
    const float horiz = std::sqrt(dx * dx + dy * dy);
    const float yaw = normalize_yaw(static_cast<float>(std::atan2(dy, dx)) * kRadToDeg);

    // Ballistic drop estimate for smoke grenade (v_max ~675 u/s, g_grenade ~320 u/s^2).
    const float strength = std::clamp(ctx.active_weapon.throw_strength(*ctx.netvars), 0.0f, 1.0f);
    const float speed = 675.0f * (0.7f * strength + 0.3f);
    const float flight_t = std::clamp(horiz / (std::max)(150.0f, speed * 0.9f), 0.0f, 1.6f);
    const float gravity =
        ctx.cvars ? (std::max)(100.0f, ctx.cvars->get_float("sv_gravity", 800.0f)) * 0.4f : 320.0f;
    const float aim_z = dz + 0.5f * gravity * flight_t * flight_t;
    const float desired_launch_pitch =
        -static_cast<float>(std::atan2(aim_z, (std::max)(1.0f, horiz))) * kRadToDeg;
    // Invert CS:GO's ThrowGrenade upward pitch bias: phi = theta - (90 - |theta|) / 9.
    float view_pitch = (desired_launch_pitch >= -10.0f)
                           ? (0.9f * (desired_launch_pitch + 10.0f))
                           : (1.125f * (desired_launch_pitch + 10.0f));
    view_pitch = std::clamp(view_pitch, -89.0f, 89.0f);

    const auto* globals = ctx.prediction->globals();
    const float cur_time =
        globals ? (static_cast<float>(ctx.local.tick_base(*ctx.netvars)) * globals->interval_per_tick)
                : 0.0f;
    const bool pin = ctx.active_weapon.pin_pulled(*ctx.netvars);
    const float throw_t = ctx.active_weapon.throw_time(*ctx.netvars);

    if (!pin && throw_t <= 0.0f) {
        if (cur_time >= ctx.active_weapon.next_primary_attack(*ctx.netvars)) {
            cmd->view_angles.x = view_pitch;
            cmd->view_angles.y = yaw;
            cmd->buttons |= kInAttack;
        }
    } else if (pin) {
        cmd->view_angles.x = view_pitch;
        cmd->view_angles.y = yaw;
        const float min_strength = (horiz < 240.0f) ? 0.55f : 0.90f;
        if (strength >= min_strength) {
            cmd->buttons &= ~(kInAttack | kInAttack2);
        } else {
            cmd->buttons |= kInAttack;
        }
    }
    return true;
}

[[nodiscard]] bool is_default_starter_pistol(std::int16_t def_idx) noexcept {
    // Glock-18 (4), P2000 (32), USP-S (61).
    return def_idx == 4 || def_idx == 32 || def_idx == 61;
}

[[nodiscard]] bool is_primary_weapon(std::int16_t def_idx, const void* winfo) noexcept {
    if (def_idx <= 0 || is_grenade_def(def_idx) || is_knife_def(def_idx) ||
        is_pistol_def(def_idx) || def_idx == 49 || def_idx == 31) {
        return false;
    }
    if (!winfo) {
        return true;
    }
    const std::int32_t wt = engine::EnginePrediction::weapon_type(winfo);
    return wt >= 2 && wt <= 6; // SMG, Rifle, Shotgun, SniperRifle, MachineGun
}

[[nodiscard]] bool is_pistol_round(const UtilityContext& ctx) noexcept {
    if (!ctx.netvars || !ctx.cvars) {
        return false;
    }
    void* game_rules = g_state.game_rules_ptr ? *g_state.game_rules_ptr : nullptr;
    if (!game_rules) {
        return false;
    }
    const auto* gr = reinterpret_cast<const std::uint8_t*>(game_rules);
    const std::int32_t off_warmup = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_CSGameRulesProxy"), engine::fnv1a_str("m_bWarmupPeriod"));
    if (off_warmup > 0 && *reinterpret_cast<const bool*>(gr + off_warmup)) {
        return false;
    }
    const std::int32_t off_rounds = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_CSGameRulesProxy"), engine::fnv1a_str("m_totalRoundsPlayed"));
    if (off_rounds <= 0) {
        return false;
    }
    const std::int32_t rounds_played = *reinterpret_cast<const std::int32_t*>(gr + off_rounds);
    const std::int32_t max_rounds = ctx.cvars->get_int("mp_maxrounds", 30);
    const std::int32_t halftime = ctx.cvars->get_int("mp_halftime", 1);
    const std::int32_t start_money = ctx.cvars->get_int("mp_startmoney", 800);

    if (start_money > 1000) {
        return false;
    }
    if (rounds_played == 0) {
        return true;
    }
    return (halftime != 0 && max_rounds > 0 && rounds_played == (max_rounds / 2));
}

[[nodiscard]] std::int32_t primary_cost(std::size_t choice) noexcept {
    switch (choice) {
        case 1: return 5000; // Auto (SCAR-20 / G3SG1)
        case 2: return 1700; // Scout (SSG08)
        case 3: return 4750; // AWP
        default: return 0;
    }
}

[[nodiscard]] const char* primary_cmd(std::size_t choice, std::int32_t team) noexcept {
    switch (choice) {
        case 1: return (team == 3) ? "buy scar20" : "buy g3sg1";
        case 2: return "buy ssg08";
        case 3: return "buy awp";
        default: return nullptr;
    }
}

[[nodiscard]] std::int32_t secondary_cost(std::size_t choice) noexcept {
    switch (choice) {
        case 1: return 300; // Dual Berettas
        case 2: return 300; // P250
        case 3: return 500; // Five-SeveN / Tec-9 / CZ75
        case 4: return 700; // Desert Eagle / R8
        default: return 0;
    }
}

[[nodiscard]] const char* secondary_cmd(std::size_t choice, std::int32_t team) noexcept {
    switch (choice) {
        case 1: return "buy elite";
        case 2: return "buy p250";
        case 3: return (team == 3) ? "buy fiveseven" : "buy tec9";
        case 4: return "buy deagle";
        default: return nullptr;
    }
}

void append_cmd(std::string& batch, const char* cmd) {
    if (!cmd || !cmd[0]) {
        return;
    }
    if (!batch.empty()) {
        batch += "; ";
    }
    batch += cmd;
}

void process_buybot(const UtilityContext& ctx) noexcept {
    if (!g_state.buybot_pending || !ctx.eng || !ctx.netvars) {
        return;
    }
    if (!ui::cfg_bool("k590")) {
        g_state.buybot_pending = false;
        return;
    }
    if (ctx.local.health(*ctx.netvars) <= 0 || !ctx.local.in_buy_zone(*ctx.netvars)) {
        return;
    }

    if (ui::cfg_bool("k591") && is_pistol_round(ctx)) {
        g_state.buybot_pending = false;
        g_state.buybot_bought_this_round = true;
        return;
    }

    bool has_primary = false;
    bool has_upgraded_pistol = false;
    bool has_he = false;
    bool has_fire = false;
    bool has_smoke = false;
    int flash_count = 0;
    bool has_zeus = false;

    const std::int32_t off_my_wpns = ctx.netvars->get_offset(
        engine::fnv1a_str("DT_BaseCombatCharacter"), engine::fnv1a_str("m_hMyWeapons"));
    if (off_my_wpns > 0) {
        const auto* handles = reinterpret_cast<const std::uint32_t*>(
            reinterpret_cast<const std::uint8_t*>(ctx.local.raw()) + off_my_wpns);
        for (int slot = 0; slot < 48; ++slot) {
            if (handles[slot] == 0xFFFFFFFFu || handles[slot] == 0u) {
                break;
            }
            const sdk::WeaponEntity wpn(ctx.eng->get_client_entity_from_handle(handles[slot]));
            if (!wpn.valid()) {
                continue;
            }
            const std::int16_t wid = wpn.item_definition_index(*ctx.netvars);
            const void* winfo = ctx.prediction ? ctx.prediction->get_weapon_info(wid) : nullptr;
            if (is_primary_weapon(wid, winfo)) {
                has_primary = true;
            } else if (is_pistol_def(wid) && !is_default_starter_pistol(wid)) {
                has_upgraded_pistol = true;
            } else if (wid == 44) {
                has_he = true;
            } else if (wid == 46 || wid == 48) {
                has_fire = true;
            } else if (wid == 45) {
                has_smoke = true;
            } else if (wid == 43) {
                ++flash_count;
            } else if (wid == 31) {
                has_zeus = true;
            }
        }
    }

    const std::int32_t team = ctx.local.team(*ctx.netvars);
    std::int32_t budget = ctx.local.account(*ctx.netvars);
    const bool only_empty = ui::cfg_bool("k595");

    std::string cmds;

    // 1. Primary / Fallback Primary
    const std::size_t prim = ui::cfg_index("k592", 0);
    const std::size_t fb_prim = ui::cfg_index("k593", 0);
    if (!(only_empty && has_primary)) {
        std::size_t chosen = 0;
        if (prim != 0 && budget >= primary_cost(prim)) {
            chosen = prim;
        } else if (fb_prim != 0 && budget >= primary_cost(fb_prim)) {
            chosen = fb_prim;
        }
        if (chosen != 0) {
            append_cmd(cmds, primary_cmd(chosen, team));
            budget -= primary_cost(chosen);
        }
    }

    // 2. Secondary
    const std::size_t sec = ui::cfg_index("k594", 0);
    if (sec != 0 && !(only_empty && has_upgraded_pistol) && budget >= secondary_cost(sec)) {
        append_cmd(cmds, secondary_cmd(sec, team));
        budget -= secondary_cost(sec);
    }

    // 3. Equipment (0=Armor, 1=Helmet, 2=Defuser, 3=Zeus)
    const std::int32_t armor = ctx.local.armor(*ctx.netvars);
    const bool has_helmet = ctx.local.has_helmet(*ctx.netvars);
    const bool has_defuser = ctx.local.has_defuser(*ctx.netvars);
    const bool want_armor = ui::cfg_multi("k597", 0);
    const bool want_helmet = ui::cfg_multi("k597", 1);
    const bool want_defuser = ui::cfg_multi("k597", 2);
    const bool want_zeus = ui::cfg_multi("k597", 3);

    if (want_helmet && (!has_helmet || armor < 100)) {
        const std::int32_t helm_cost = (armor >= 100) ? 350 : 1000;
        if (budget >= helm_cost) {
            append_cmd(cmds, "buy vesthelm");
            budget -= helm_cost;
        } else if (want_armor && armor < 100 && budget >= 650) {
            append_cmd(cmds, "buy vest");
            budget -= 650;
        }
    } else if (want_armor && armor < 100 && budget >= 650) {
        append_cmd(cmds, "buy vest");
        budget -= 650;
    }

    if (want_defuser && team == 3 && !has_defuser && budget >= 400) {
        append_cmd(cmds, "buy defuser");
        budget -= 400;
    }

    if (want_zeus && !has_zeus && budget >= 200) {
        append_cmd(cmds, "buy taser");
        budget -= 200;
    }

    // 4. Grenades (0=High Explosive, 1=Fire, 2=Smoke, 3=Flash)
    if (ui::cfg_multi("k596", 0) && !has_he && budget >= 300) {
        append_cmd(cmds, "buy hegrenade");
        budget -= 300;
    }
    const std::int32_t fire_cost = (team == 3) ? 600 : 400;
    if (ui::cfg_multi("k596", 1) && !has_fire && budget >= fire_cost) {
        append_cmd(cmds, (team == 3) ? "buy incgrenade" : "buy molotov");
        budget -= fire_cost;
    }
    if (ui::cfg_multi("k596", 2) && !has_smoke && budget >= 300) {
        append_cmd(cmds, "buy smokegrenade");
        budget -= 300;
    }
    if (ui::cfg_multi("k596", 3) && flash_count < 1 && budget >= 200) {
        append_cmd(cmds, "buy flashbang");
        budget -= 200;
    }

    if (!cmds.empty()) {
        ctx.eng->execute_client_cmd(cmds.c_str());
    }
    g_state.buybot_pending = false;
    g_state.buybot_bought_this_round = true;
}

[[nodiscard]] core::Vec3 angle_to_forward(float pitch_deg, float yaw_deg) noexcept {
    const float pr = pitch_deg * kDegToRad;
    const float yr = yaw_deg * kDegToRad;
    const float cp = std::cos(pr);
    return core::Vec3{cp * std::cos(yr), cp * std::sin(yr), -std::sin(pr)};
}

[[nodiscard]] bool is_supported_auto_release_def(std::int16_t def_idx) noexcept {
    // Skeet GrenadeCommandRuntime::supported (0x17800u << 32): Flash, HE, Smoke, Molotov, Incendiary.
    return def_idx == 43 || def_idx == 44 || def_idx == 45 || def_idx == 46 || def_idx == 48;
}

[[nodiscard]] float weapon_move_max_speed(const sdk::PlayerEntity& local,
                                          const sdk::WeaponEntity& weapon,
                                          const void* weapon_info,
                                          const engine::NetvarManager& netvars) noexcept {
    float max_spd = 245.0f;
    if (weapon_info && weapon.valid()) {
        const float w_spd =
            engine::EnginePrediction::weapon_max_speed(weapon_info, weapon.weapon_mode(netvars));
        if (w_spd > 50.0f && w_spd <= 260.0f) {
            max_spd = w_spd;
        }
    }
    if (local.valid()) {
        const std::int32_t off_max = netvars.get_offset(
            engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_flMaxspeed"));
        if (off_max > 0) {
            const float p_max = *reinterpret_cast<const float*>(
                reinterpret_cast<const std::uint8_t*>(local.raw()) + off_max);
            if (p_max > 50.0f && p_max < max_spd) {
                max_spd = p_max;
            }
        }
    }
    return max_spd;
}

// Simulates the local player's 0.1s grenade-windup movement preroll (Skeet grenade_command.cpp:181-219
// & grenade_live_hud.cpp:143-164) so eye launch position and player velocity match the actual throw tick.
void simulate_windup_player_movement(const sdk::PlayerEntity& local,
                                     const engine::CvarManager& cvars,
                                     const engine::EngineTrace& trace,
                                     const sdk::UserCmd& move_cmd,
                                     float dt,
                                     int ticks,
                                     std::int32_t initial_flags,
                                     float max_weapon_speed,
                                     core::Vec3& in_out_origin,
                                     core::Vec3& in_out_velocity,
                                     float& in_out_view_z) noexcept {
    if (ticks <= 0 || dt <= 0.0001f || !trace.valid() || !local.valid()) {
        return;
    }

    const float sv_gravity = (std::max)(100.0f, cvars.get_float("sv_gravity", 800.0f));
    const float sv_friction = cvars.sv_friction();
    const float sv_stopspeed = cvars.sv_stopspeed();
    const float sv_accel = cvars.sv_accelerate();
    const float sv_airaccel = cvars.sv_airaccelerate();
    const bool accel_use_wpn = cvars.sv_accelerate_use_weapon_speed();
    const float surf_fric_raw = local.surface_friction();
    const float surf_fric = (surf_fric_raw > 0.01f) ? surf_fric_raw : 1.0f;

    bool on_ground = (initial_flags & kFlOnGround) != 0;
    const bool ducking = (initial_flags & kFlDucking) != 0 || (move_cmd.buttons & kInDuck) != 0;
    const bool walking = !ducking && (move_cmd.buttons & kInSpeed) != 0;
    if (ducking && in_out_view_z > 54.0f) {
        in_out_view_z = 46.0f;
    }

    const core::Vec3 hull_mins{-16.0f, -16.0f, 0.0f};
    const core::Vec3 hull_maxs{16.0f, 16.0f, ducking ? 54.0f : 72.0f};
    engine::TraceFilterSimple filter(local.raw());
    engine::Ray_t ray{};
    engine::GameTrace tr{};

    const float yaw_rad = move_cmd.view_angles.y * kDegToRad;
    const float cy = std::cos(yaw_rad);
    const float sy = std::sin(yaw_rad);
    const core::Vec3 fwd2d{cy, sy, 0.0f};
    const core::Vec3 right2d{sy, -cy, 0.0f};

    float speed_cap = max_weapon_speed;
    if (ducking) {
        speed_cap *= 0.34f;
    } else if (walking) {
        speed_cap *= 0.52f;
    }

    core::Vec3 wish_vel{
        fwd2d.x * move_cmd.forward_move + right2d.x * move_cmd.side_move,
        fwd2d.y * move_cmd.forward_move + right2d.y * move_cmd.side_move,
        0.0f,
    };
    float wish_spd = std::sqrt(wish_vel.x * wish_vel.x + wish_vel.y * wish_vel.y);
    core::Vec3 wish_dir{};
    if (wish_spd > 0.0001f) {
        wish_dir.x = wish_vel.x / wish_spd;
        wish_dir.y = wish_vel.y / wish_spd;
        if (wish_spd > speed_cap) {
            wish_spd = speed_cap;
        }
    } else {
        wish_spd = 0.0f;
    }

    for (int step = 0; step < ticks; ++step) {
        // Categorize ground before movement tick
        if (in_out_velocity.z > 140.0f) {
            on_ground = false;
        } else {
            const core::Vec3 down{in_out_origin.x, in_out_origin.y, in_out_origin.z - 2.0f};
            ray.init(in_out_origin, down, hull_mins, hull_maxs);
            trace.trace_ray(ray, engine::kMaskPlayerSolid, &filter, tr);
            on_ground = (tr.fraction < 1.0f && !tr.start_solid && tr.plane.normal.z >= 0.7f);
        }

        if (on_ground) {
            in_out_velocity.z = 0.0f;
            const float spd2d =
                std::sqrt(in_out_velocity.x * in_out_velocity.x + in_out_velocity.y * in_out_velocity.y);
            if (spd2d >= 0.1f) {
                const float control = (spd2d < sv_stopspeed) ? sv_stopspeed : spd2d;
                const float drop = control * sv_friction * surf_fric * dt;
                const float new_spd = (std::max)(0.0f, spd2d - drop);
                if (new_spd != spd2d) {
                    const float scale = new_spd / spd2d;
                    in_out_velocity.x *= scale;
                    in_out_velocity.y *= scale;
                }
            } else {
                in_out_velocity.x = 0.0f;
                in_out_velocity.y = 0.0f;
            }

            if (wish_spd > 0.0f) {
                const float cur_proj =
                    in_out_velocity.x * wish_dir.x + in_out_velocity.y * wish_dir.y;
                const float add_spd = wish_spd - cur_proj;
                if (add_spd > 0.0f) {
                    float accel_scale = accel_use_wpn ? max_weapon_speed : (std::max)(250.0f, wish_spd);
                    if (ducking) {
                        accel_scale *= 0.34f;
                    }
                    float accel = sv_accel;
                    if (walking) {
                        const float walk_spd = max_weapon_speed * 0.52f;
                        const float clamped_proj = (std::max)(cur_proj, 0.0f);
                        if (clamped_proj > walk_spd - 5.0f) {
                            const float frac =
                                1.0f - std::clamp((clamped_proj - (walk_spd - 5.0f)) / 5.0f, 0.0f, 1.0f);
                            accel *= frac;
                        }
                    }
                    const float acc_spd =
                        (std::min)(add_spd, accel * dt * accel_scale * surf_fric);
                    in_out_velocity.x += wish_dir.x * acc_spd;
                    in_out_velocity.y += wish_dir.y * acc_spd;
                }
            }

            const core::Vec3 dst{
                in_out_origin.x + in_out_velocity.x * dt,
                in_out_origin.y + in_out_velocity.y * dt,
                in_out_origin.z,
            };
            ray.init(in_out_origin, dst, hull_mins, hull_maxs);
            trace.trace_ray(ray, engine::kMaskPlayerSolid, &filter, tr);
            in_out_origin = tr.end_pos;
            if (tr.fraction < 1.0f) {
                const float backoff =
                    in_out_velocity.x * tr.plane.normal.x + in_out_velocity.y * tr.plane.normal.y;
                in_out_velocity.x -= tr.plane.normal.x * backoff;
                in_out_velocity.y -= tr.plane.normal.y * backoff;
                const float rem_dt = (1.0f - tr.fraction) * dt;
                if (rem_dt > 0.0001f) {
                    const core::Vec3 slide_dst{
                        in_out_origin.x + in_out_velocity.x * rem_dt,
                        in_out_origin.y + in_out_velocity.y * rem_dt,
                        in_out_origin.z,
                    };
                    ray.init(in_out_origin, slide_dst, hull_mins, hull_maxs);
                    trace.trace_ray(ray, engine::kMaskPlayerSolid, &filter, tr);
                    in_out_origin = tr.end_pos;
                }
            }
        } else {
            in_out_velocity.z -= sv_gravity * 0.5f * dt;

            if (wish_spd > 0.0f) {
                const float air_wish = (std::min)(wish_spd, 30.0f);
                const float cur_proj =
                    in_out_velocity.x * wish_dir.x + in_out_velocity.y * wish_dir.y;
                const float add_spd = air_wish - cur_proj;
                if (add_spd > 0.0f) {
                    const float acc_spd = (std::min)(add_spd, sv_airaccel * wish_spd * dt);
                    in_out_velocity.x += wish_dir.x * acc_spd;
                    in_out_velocity.y += wish_dir.y * acc_spd;
                }
            }

            const core::Vec3 dst{
                in_out_origin.x + in_out_velocity.x * dt,
                in_out_origin.y + in_out_velocity.y * dt,
                in_out_origin.z + in_out_velocity.z * dt,
            };
            ray.init(in_out_origin, dst, hull_mins, hull_maxs);
            trace.trace_ray(ray, engine::kMaskPlayerSolid, &filter, tr);
            in_out_origin = tr.end_pos;
            if (tr.fraction < 1.0f) {
                const float backoff = in_out_velocity.x * tr.plane.normal.x +
                                      in_out_velocity.y * tr.plane.normal.y +
                                      in_out_velocity.z * tr.plane.normal.z;
                in_out_velocity.x -= tr.plane.normal.x * backoff;
                in_out_velocity.y -= tr.plane.normal.y * backoff;
                in_out_velocity.z -= tr.plane.normal.z * backoff;
                if (tr.plane.normal.z >= 0.7f) {
                    on_ground = true;
                    in_out_velocity.z = 0.0f;
                } else {
                    const float rem_dt = (1.0f - tr.fraction) * dt;
                    if (rem_dt > 0.0001f) {
                        const core::Vec3 slide_dst{
                            in_out_origin.x + in_out_velocity.x * rem_dt,
                            in_out_origin.y + in_out_velocity.y * rem_dt,
                            in_out_origin.z + in_out_velocity.z * rem_dt,
                        };
                        ray.init(in_out_origin, slide_dst, hull_mins, hull_maxs);
                        trace.trace_ray(ray, engine::kMaskPlayerSolid, &filter, tr);
                        in_out_origin = tr.end_pos;
                    }
                }
            }

            if (!on_ground) {
                in_out_velocity.z -= sv_gravity * 0.5f * dt;
            }
        }
    }
}

// 1:1 port of Skeet esp::prepare_grenade_throw (0x433BAB00..0x433BB16C, grenade_prediction_launch.cpp:64-103)
// reconciled with client.dll CCSWeaponBaseGrenade::ThrowGrenade (0x1069B4E0).
GrenadeLaunchPreview prepare_grenade_throw_impl(const core::Vec3& eye_position,
                                                core::Vec3 player_velocity,
                                                const core::Vec3& view_angles,
                                                const core::Vec3& aim_punch,
                                                float raw_strength,
                                                float raw_throw_velocity,
                                                float recoil_scale,
                                                bool compensate_movement,
                                                bool zero_slow_movement,
                                                void* owner_raw,
                                                const engine::EngineTrace& trace) noexcept {
    if (zero_slow_movement) {
        const float vlen = std::sqrt((player_velocity.x * player_velocity.x +
                                      player_velocity.y * player_velocity.y) +
                                     player_velocity.z * player_velocity.z);
        if (vlen < 10.0f) {
            player_velocity = {};
        }
    }

    core::Vec3 angles = view_angles;
    const float strength = std::clamp(raw_strength, 0.0f, 1.0f);
    const float clamped_throw_vel =
        std::clamp(raw_throw_velocity * 0.8999999761581421f, 15.0f, 750.0f);
    const float speed =
        (strength * 0.699999988079071f + 0.30000001192092896f) * clamped_throw_vel;

    if (compensate_movement) {
        const float vel_sq =
            (player_velocity.x * player_velocity.x + player_velocity.y * player_velocity.y) +
            player_velocity.z * player_velocity.z;
        if (vel_sq > 4.0f) {
            compensate_grenade_movement(player_velocity, speed, angles);
        }
    } else {
        // Without super_toss, CS:GO ThrowGrenade (0x1069B4E0) adds scaled m_aimPunchAngle.
        angles.x += aim_punch.x * recoil_scale;
        angles.y += aim_punch.y * recoil_scale;
    }

    while (angles.x > 180.0f) angles.x -= 360.0f;
    while (angles.x < -180.0f) angles.x += 360.0f;
    if (angles.x > 90.0f) {
        angles.x -= 360.0f;
    } else if (angles.x < -90.0f) {
        angles.x += 360.0f;
    }
    angles.x -= ((90.0f - std::fabs(angles.x)) * 10.0f) / 90.0f;

    const core::Vec3 direction = angle_to_forward(angles.x, angles.y);
    const core::Vec3 src{
        eye_position.x,
        eye_position.y,
        (eye_position.z - 12.0f) + strength * 12.0f,
    };
    const core::Vec3 dst{
        src.x + direction.x * 22.0f,
        src.y + direction.y * 22.0f,
        src.z + direction.z * 22.0f,
    };

    core::Vec3 hit_end = dst;
    if (trace.valid()) {
        const core::Vec3 hull_mins{-2.0f, -2.0f, -2.0f};
        const core::Vec3 hull_maxs{2.0f, 2.0f, 2.0f};
        engine::Ray_t ray{};
        engine::GameTrace tr{};
        engine::TraceFilterSimple filter(owner_raw);
        ray.init(src, dst, hull_mins, hull_maxs);
        trace.trace_ray(ray, kMaskGrenadeLaunch, &filter, tr);
        hit_end = tr.end_pos;
    }

    GrenadeLaunchPreview out{};
    out.position = {
        hit_end.x - direction.x * 6.0f,
        hit_end.y - direction.y * 6.0f,
        hit_end.z - direction.z * 6.0f,
    };
    out.velocity = {
        speed * direction.x + player_velocity.x * 1.25f,
        speed * direction.y + player_velocity.y * 1.25f,
        speed * direction.z + player_velocity.z * 1.25f,
    };
    out.angles = angles;
    out.strength = strength;
    out.speed = speed;
    return out;
}

[[nodiscard]] bool simulate_grenade_detonation(const UtilityContext& ctx,
                                               const sdk::UserCmd* cmd,
                                               std::int16_t def_idx,
                                               core::Vec3& out_det_pos) noexcept {
    if (!ctx.trace || !ctx.trace->valid() || !ctx.netvars || !ctx.prediction || !ctx.cvars) {
        return false;
    }
    const auto* globals = ctx.prediction->globals();
    const float dt =
        (globals && globals->interval_per_tick > 0.001f) ? globals->interval_per_tick
                                                         : (1.0f / 64.0f);

    // Exact Skeet grenade_command.cpp:176-219 0.1s windup player movement preroll.
    core::Vec3 origin = ctx.local.origin(*ctx.netvars);
    core::Vec3 velocity = ctx.local.velocity(*ctx.netvars);
    float view_z = ctx.local.view_offset(*ctx.netvars).z;
    const float speed_sq =
        (velocity.x * velocity.x + velocity.y * velocity.y) + velocity.z * velocity.z;
    if (speed_sq > 0.0f) {
        int preroll_ticks = 0;
        const float cur_t = globals ? globals->cur_time : 0.0f;
        const float limit_t = cur_t + 0.10000000149011612f;
        float t = cur_t + dt;
        for (;;) {
            ++preroll_ticks;
            if (t > limit_t || preroll_ticks >= 16) {
                break;
            }
            t += dt;
        }
        const float max_wpn_spd =
            weapon_move_max_speed(ctx.local, ctx.active_weapon, ctx.weapon_info, *ctx.netvars);
        simulate_windup_player_movement(ctx.local, *ctx.cvars, *ctx.trace, *cmd, dt, preroll_ticks,
                                        ctx.local.flags(*ctx.netvars), max_wpn_spd, origin,
                                        velocity, view_z);
    }
    const core::Vec3 eye{origin.x, origin.y, origin.z + view_z};

    float strength = 0.5f;
    if (cmd->buttons & kInAttack) {
        strength = 1.0f;
    }
    if (cmd->buttons & kInAttack2) {
        strength -= 0.5f;
    }
    const float prev_strength =
        std::clamp(ctx.active_weapon.throw_strength(*ctx.netvars), 0.0f, 1.0f);
    const float delta_s = strength - prev_strength;
    const float max_step = dt * 1.2999999523162842f;
    if (delta_s > max_step) {
        strength = prev_strength + max_step;
    } else if (delta_s < -max_step) {
        strength = prev_strength - max_step;
    }
    strength = std::clamp(strength, 0.0f, 1.0f);

    const bool compensate = ui::cfg_bool("k586");
    const core::Vec3 aim_punch = ctx.local.aim_punch(*ctx.netvars);
    const float recoil_scale = ctx.cvars->get_float("weapon_recoil_scale", 2.0f);
    const GrenadeLaunchPreview launch = prepare_grenade_throw_impl(
        eye, velocity, cmd->view_angles, aim_punch, strength, ctx.active_weapon.throw_velocity(),
        recoil_scale, compensate, /*zero_slow_movement=*/false, ctx.local.raw(), *ctx.trace);

    core::Vec3 pos = launch.position;
    core::Vec3 vel = launch.velocity;
    const core::Vec3 hull_mins{-2.0f, -2.0f, -2.0f};
    const core::Vec3 hull_maxs{2.0f, 2.0f, 2.0f};
    engine::Ray_t ray{};
    engine::GameTrace tr{};
    engine::TraceFilterSimple filter(ctx.local.raw());

    const float sv_gravity = (std::max)(100.0f, ctx.cvars->get_float("sv_gravity", 800.0f));
    const float gravity = sv_gravity * 0.4f;
    const float molotov_time =
        (std::max)(0.2f, ctx.cvars->get_float("molotov_throw_detonate_time", 2.0f));
    const bool is_fire = (def_idx == 46 || def_idx == 48);
    const bool is_smoke = (def_idx == 45);
    const float max_time = is_fire ? molotov_time : (is_smoke ? 3.5f : 1.5f);
    const int max_steps = std::clamp(static_cast<int>(max_time / dt + 0.5f), 1, 256);

    for (int step = 0; step < max_steps; ++step) {
        vel.z -= gravity * dt * 0.5f;
        const core::Vec3 next_pos{
            pos.x + vel.x * dt,
            pos.y + vel.y * dt,
            pos.z + vel.z * dt,
        };
        ray.init(pos, next_pos, hull_mins, hull_maxs);
        ctx.trace->trace_ray(ray, kMaskGrenadeLaunch, &filter, tr);
        pos = tr.end_pos;

        if (tr.fraction < 1.0f) {
            if (is_fire && tr.plane.normal.z > 0.7071f) {
                break;
            }
            const float dot = vel.x * tr.plane.normal.x + vel.y * tr.plane.normal.y +
                              vel.z * tr.plane.normal.z;
            vel.x = (vel.x - 2.0f * dot * tr.plane.normal.x) * 0.45f;
            vel.y = (vel.y - 2.0f * dot * tr.plane.normal.y) * 0.45f;
            vel.z = (vel.z - 2.0f * dot * tr.plane.normal.z) * 0.45f;

            const float spd_sq = vel.x * vel.x + vel.y * vel.y + vel.z * vel.z;
            if (is_smoke && tr.plane.normal.z > 0.7f && spd_sq < 400.0f) {
                break;
            }
        }
        vel.z -= gravity * dt * 0.5f;
    }

    out_det_pos = pos;
    return true;
}

[[nodiscard]] bool has_grenade_los(const UtilityContext& ctx, const core::Vec3& from,
                                   const core::Vec3& to, void* target_entity) noexcept {
    engine::Ray_t ray{};
    engine::GameTrace tr{};
    engine::TraceFilterSimple filter(ctx.local.raw());
    const core::Vec3 raised_from{from.x, from.y, from.z + 2.0f};
    ray.init(raised_from, to);
    ctx.trace->trace_ray(ray, engine::kMaskSolidBrushOnly, &filter, tr);
    return tr.fraction >= 0.98f || (target_entity && tr.hit_entity == target_entity);
}

[[nodiscard]] bool auto_release_enabled_for_def(std::int16_t def_idx) noexcept {
    if (!is_supported_auto_release_def(def_idx)) {
        return false;
    }
    if (def_idx == 46 || def_idx == 48) {
        return ui::cfg_bool("k600");
    }
    if (def_idx == 45) {
        return ui::cfg_bool("k601");
    }
    if (def_idx == 44) {
        return ui::cfg_bool("k602");
    }
    return false;
}

[[nodiscard]] bool is_release_recent_locked(const sdk::GlobalVarsBase* globals) noexcept {
    if (!g_state.released_valid || !globals || globals->interval_per_tick <= 0.0001f) {
        return false;
    }
    const std::int32_t diff = std::abs(g_state.released_tick_count - globals->tick_count);
    const std::int32_t max_ticks =
        static_cast<std::int32_t>(0.25f / globals->interval_per_tick + 0.5f);
    return diff < max_ticks;
}

void process_auto_nade_release(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!ctx.eng || !ctx.netvars || !ctx.trace || !ctx.trace->valid()) {
        return;
    }
    const std::int16_t def_idx = ctx.active_weapon.item_definition_index(*ctx.netvars);
    const bool is_fire = (def_idx == 46 || def_idx == 48);
    const bool is_smoke = (def_idx == 45);
    const bool is_he = (def_idx == 44);
    if (!is_fire && !is_smoke && !is_he) {
        return;
    }

    const bool fire_on = is_fire && ui::cfg_bool("k600");
    const bool smoke_on = is_smoke && ui::cfg_bool("k601");
    const bool he_on = is_he && ui::cfg_bool("k602");
    if (!fire_on && !smoke_on && !he_on) {
        return;
    }

    if (!(cmd->buttons & (kInAttack | kInAttack2)) ||
        !ctx.active_weapon.pin_pulled(*ctx.netvars) ||
        ctx.active_weapon.throw_time(*ctx.netvars) > 0.0f) {
        return;
    }

    core::Vec3 det_pos{};
    if (!simulate_grenade_detonation(ctx, cmd, def_idx, det_pos)) {
        return;
    }

    bool should_release = false;
    if (smoke_on) {
        core::Vec3 dummy_flame{};
        if (find_closest_inferno_flame(ctx, det_pos, 155.0f, dummy_flame)) {
            should_release = true;
        }
    }

    if (!should_release) {
        const std::int32_t local_id = ctx.eng->get_local_player();
        const std::int32_t local_team = ctx.local.team(*ctx.netvars);
        const std::int32_t max_clients = (std::min)(ctx.eng->get_max_clients(), 64);
        const float min_he_dmg = ui::cfg_float("k603", 50.0f);

        for (std::int32_t i = 1; i <= max_clients; ++i) {
            if (i == local_id) {
                continue;
            }
            const sdk::PlayerEntity enemy(ctx.eng->get_client_entity(i));
            if (!enemy.valid() || enemy.dormant() || enemy.health(*ctx.netvars) <= 0 ||
                enemy.team(*ctx.netvars) == local_team) {
                continue;
            }
            const core::Vec3 e_orig = enemy.origin(*ctx.netvars);
            const core::Vec3 e_mins = enemy.mins(*ctx.netvars);
            const core::Vec3 e_maxs = enemy.maxs(*ctx.netvars);
            const core::Vec3 e_center{
                e_orig.x,
                e_orig.y,
                e_orig.z + 0.5f * (e_mins.z + e_maxs.z),
            };
            const float dx = e_center.x - det_pos.x;
            const float dy = e_center.y - det_pos.y;
            const float dz = e_center.z - det_pos.z;
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

            if (he_on) {
                if (dist <= 350.0f && has_grenade_los(ctx, det_pos, e_center, enemy.raw())) {
                    const float d = (std::max)(0.0f, dist - 25.0f) / 140.0f;
                    float dmg = (std::min)(98.0f, 105.0f * std::exp(-0.5f * d * d));
                    if (enemy.armor(*ctx.netvars) > 0) {
                        dmg *= 0.575f;
                    }
                    if (dmg >= min_he_dmg) {
                        should_release = true;
                        break;
                    }
                }
            } else if (fire_on) {
                const float horiz = std::sqrt(dx * dx + dy * dy);
                if (horiz <= 165.0f && std::fabs(dz) <= 80.0f &&
                    has_grenade_los(ctx, det_pos, e_center, enemy.raw())) {
                    should_release = true;
                    break;
                }
            } else if (smoke_on) {
                const float horiz = std::sqrt(dx * dx + dy * dy);
                if (horiz <= 144.0f && std::fabs(dz) <= 90.0f) {
                    should_release = true;
                    break;
                }
            }
        }
    }

    if (should_release) {
        const sdk::UserCmd latched_cmd = *cmd;
        cmd->buttons &= ~(kInAttack | kInAttack2);
        if (ctx.prediction && ctx.prediction->globals()) {
            std::scoped_lock lock(g_state.grenade_mtx);
            g_state.released_valid = true;
            g_state.released_command = latched_cmd;
            g_state.released_tick_count = ctx.prediction->globals()->tick_count;
            g_state.release_command_number = cmd->command_number + 1;
        }
    }
}

// 1:1 port of Skeet GrenadeCommandRuntime::process_throw_release (grenade_command.cpp:292-350):
// fires ONLY on the exact server ThrowGrenade tick (!pin && throw_time > 0 && tick_base * dt > throw_time)
// instead of flicking angles across 10..16 windup/grace ticks.
void process_super_toss(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!ctx.netvars || !ctx.prediction || !ctx.cvars) {
        return;
    }
    const std::int16_t def_idx = ctx.active_weapon.item_definition_index(*ctx.netvars);
    const std::int32_t wtype =
        ctx.weapon_info ? engine::EnginePrediction::weapon_type(ctx.weapon_info) : -1;
    if (wtype != kWeaponTypeGrenade && !is_grenade_def(def_idx)) {
        return;
    }

    const auto* globals = ctx.prediction->globals();
    if (!globals || globals->interval_per_tick <= 0.0001f) {
        return;
    }

    const bool pin = ctx.active_weapon.pin_pulled(*ctx.netvars);
    const float throw_t = ctx.active_weapon.throw_time(*ctx.netvars);
    const std::int32_t raw_tick_base = ctx.local.tick_base(*ctx.netvars);

    // Track effective tick_base across back-to-back CL_Move commands within a single render frame
    // (before CPrediction::RunCommand advances m_nTickBase) so multi-cmd frames never miss ThrowGrenade.
    std::int32_t effective_tick_base = raw_tick_base;
    {
        std::scoped_lock lock(g_state.grenade_mtx);
        if (pin && (cmd->buttons & (kInAttack | kInAttack2)) != 0) {
            g_state.released_valid = false;
            g_state.release_command_number = 0;
        }
        if (raw_tick_base != g_state.last_raw_tick_base ||
            cmd->command_number < g_state.last_cmd_at_tick_base) {
            g_state.last_raw_tick_base = raw_tick_base;
            g_state.last_cmd_at_tick_base = cmd->command_number;
        } else {
            const std::int32_t cmd_delta =
                std::clamp(cmd->command_number - g_state.last_cmd_at_tick_base, 0, 8);
            effective_tick_base = raw_tick_base + cmd_delta;
        }
    }

    const std::int32_t throw_tick = after_throw_tick(throw_t, globals->interval_per_tick);
    if (pin || !(throw_t > 0.0f) || effective_tick_base < (throw_tick - 1)) {
        return;
    }

    if (auto_release_enabled_for_def(def_idx)) {
        std::scoped_lock lock(g_state.grenade_mtx);
        if (is_release_recent_locked(globals)) {
            cmd->view_angles.x = g_state.released_command.view_angles.x;
            cmd->view_angles.y = g_state.released_command.view_angles.y;
        }
    }

    if (ui::cfg_bool("k586")) {
        apply_super_toss_angles(ctx.local, ctx.active_weapon, *ctx.netvars, *ctx.cvars,
                                cmd->view_angles, -1.0f, /*subtract_recoil=*/true);
    }
}

} // namespace

bool is_grenade_item(std::int16_t def_idx) noexcept {
    return is_grenade_def(def_idx);
}

// Skeet esp::compensate_grenade_movement (0x433E76A9, grenade_prediction_launch.cpp:26-63)
// with exact CS:GO ThrowGrenade (0x1069B4E0) pitch-bias pre-application & inverse so
// cos(throw_pitch) * sin(yaw) * speed + 1.25 * vel_perp == 0.000 u/s at every pitch.
void compensate_grenade_movement(const core::Vec3& velocity, float speed,
                                 core::Vec3& in_out_angles) noexcept {
    if (speed <= 0.001f) {
        return;
    }

    float pitch_in = in_out_angles.x;
    while (pitch_in > 180.0f) pitch_in -= 360.0f;
    while (pitch_in < -180.0f) pitch_in += 360.0f;
    pitch_in = std::clamp(pitch_in, -89.0f, 89.0f);

    // CS:GO ThrowGrenade (0x1069B4E0) maps view pitch theta -> launch pitch phi = theta - (90 - |theta|) / 9.
    const float desired_launch_pitch =
        pitch_in - ((90.0f - std::fabs(pitch_in)) * 10.0f) / 90.0f;
    const core::Vec3 direction = angle_to_forward(desired_launch_pitch, in_out_angles.y);
    const float dir_len =
        std::sqrt((direction.x * direction.x + direction.y * direction.y) + direction.z * direction.z);
    const float inv_dir = 1.0f / (dir_len + (std::numeric_limits<float>::epsilon)());
    const core::Vec3 unit{inv_dir * direction.x, inv_dir * direction.y, inv_dir * direction.z};

    const core::Vec3 opposite{-velocity.x, -velocity.y, -velocity.z};
    const float vel_len =
        std::sqrt((velocity.x * velocity.x + velocity.y * velocity.y) + velocity.z * velocity.z);
    const float opp_len =
        std::sqrt((opposite.x * opposite.x + opposite.y * opposite.y) + opposite.z * opposite.z);
    const float inv_opp = 1.0f / (opp_len + (std::numeric_limits<float>::epsilon)());
    const float alignment = ((opposite.y * inv_opp) * unit.y + (opposite.x * inv_opp) * unit.x) +
                            (opposite.z * inv_opp) * unit.z;

    const float disc = (((25.0f * alignment) * alignment) * vel_len) * vel_len +
                       (16.0f * speed) * speed - (25.0f * vel_len) * vel_len;
    if (disc < 0.0f) {
        return;
    }
    // Retaining negative travel roots matches Skeet 0x433E76A9 and keeps lateral drift
    // cancellation working on backward underhand/medium throws (where 1.25*|vel| > speed).
    const float travel = (std::sqrt(disc) - (5.0f * vel_len) * alignment) * 0.25f;
    const float inv_speed = 1.0f / speed;
    const core::Vec3 result{
        (travel * unit.x - velocity.x * 1.25f) * inv_speed,
        (travel * unit.y - velocity.y * 1.25f) * inv_speed,
        (travel * unit.z - velocity.z * 1.25f) * inv_speed,
    };

    float launch_pitch = 0.0f;
    float yaw = 0.0f;
    if (result.y == 0.0f && result.x == 0.0f) {
        launch_pitch = (result.z <= 0.0f) ? 90.0f : -90.0f;
    } else {
        yaw = static_cast<float>(
                  std::atan2(static_cast<double>(result.y), static_cast<double>(result.x))) *
              kRadToDeg;
        const float horizontal = std::sqrt(result.x * result.x + result.y * result.y);
        launch_pitch = static_cast<float>(
                           std::atan2(static_cast<double>(-result.z), static_cast<double>(horizontal))) *
                       kRadToDeg;
    }

    // Exact inverse of phi = theta - (90 - |theta|) / 9 so ThrowGrenade lands at launch_pitch.
    const float clamped_lp = std::clamp(launch_pitch, -89.0f, 89.0f);
    const float view_pitch = std::clamp(
        (clamped_lp >= -10.0f) ? (0.9f * (clamped_lp + 10.0f)) : (1.125f * (clamped_lp + 10.0f)),
        -89.0f, 89.0f);

    if (std::isfinite(view_pitch) && std::isfinite(yaw)) {
        in_out_angles.x = view_pitch;
        in_out_angles.y = yaw;
    }
}

void apply_super_toss_angles(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                             const engine::NetvarManager& netvars,
                             const engine::CvarManager& cvars, core::Vec3& in_out_angles,
                             float override_strength, bool subtract_recoil) noexcept {
    if (!local.valid() || !weapon.valid()) {
        return;
    }
    const core::Vec3 velocity = local.velocity(netvars);
    const float vel_sq =
        (velocity.x * velocity.x + velocity.y * velocity.y) + velocity.z * velocity.z;
    if (vel_sq > 4.0f) {
        const float throw_vel =
            std::clamp(weapon.throw_velocity() * 0.8999999761581421f, 15.0f, 750.0f);
        const float raw_strength =
            (override_strength >= 0.0f) ? override_strength : weapon.throw_strength(netvars);
        const float strength = std::clamp(raw_strength, 0.0f, 1.0f);
        const float effective_speed =
            (strength * 0.699999988079071f + 0.30000001192092896f) * throw_vel;
        compensate_grenade_movement(velocity, effective_speed, in_out_angles);
    }

    if (subtract_recoil) {
        // Subtract scaled aim_punch after atan2 so CS:GO ThrowGrenade (cmd.angles + punch)
        // cancels punch completely even while moving.
        const core::Vec3 aim_punch = local.aim_punch(netvars);
        const float recoil_scale = cvars.get_float("weapon_recoil_scale", 2.0f);
        in_out_angles.x -= aim_punch.x * recoil_scale;
        in_out_angles.y -= aim_punch.y * recoil_scale;
        in_out_angles.z -= aim_punch.z * recoil_scale;
    }
}

// 1:1 port of Skeet GrenadeLiveScene::Storage::draw launch pipeline (grenade_live_hud.cpp:66-185).
bool compute_visual_grenade_launch(const sdk::PlayerEntity& local,
                                   const sdk::WeaponEntity& weapon,
                                   const void* weapon_info,
                                   const engine::NetvarManager& netvars,
                                   const engine::CvarManager& cvars,
                                   const engine::EngineTrace& trace,
                                   const engine::EnginePrediction& prediction,
                                   const core::Vec3& engine_view_angles,
                                   bool super_toss_enabled,
                                   GrenadeLaunchPreview& out_launch) noexcept {
    if (!local.valid() || !weapon.valid()) {
        return false;
    }

    const auto* globals = prediction.globals();
    const float dt =
        (globals && globals->interval_per_tick > 0.001f) ? globals->interval_per_tick
                                                         : (1.0f / 64.0f);

    core::Vec3 smooth_vel{};
    sdk::UserCmd captured_cmd{};
    bool has_captured = false;
    {
        std::scoped_lock lock(g_state.grenade_mtx);
        if (g_state.velocity_initialized) {
            // Skeet grenade_live_hud.cpp:66-70 exponential velocity smoothing (alpha = 0.2f).
            g_state.trajectory_velocity.x +=
                (g_state.live_velocity.x - g_state.trajectory_velocity.x) * 0.2f;
            g_state.trajectory_velocity.y +=
                (g_state.live_velocity.y - g_state.trajectory_velocity.y) * 0.2f;
            g_state.trajectory_velocity.z +=
                (g_state.live_velocity.z - g_state.trajectory_velocity.z) * 0.2f;
            smooth_vel = g_state.trajectory_velocity;
        } else {
            smooth_vel = local.velocity(netvars);
        }
        has_captured = g_state.captured_valid;
        captured_cmd = g_state.captured_command;
    }

    core::Vec3 origin = local.abs_origin();
    const core::Vec3 view_off = local.view_offset(netvars);
    float view_z = view_off.z;
    core::Vec3 velocity = smooth_vel;

    const bool pin = weapon.pin_pulled(netvars);
    const float throw_t = weapon.throw_time(netvars);
    const float vel_sq =
        (velocity.x * velocity.x + velocity.y * velocity.y) + velocity.z * velocity.z;
    if (has_captured && vel_sq >= 80.0f && trace.valid()) {
        int preroll_ticks = static_cast<int>(std::ceil(0.1f / dt));
        if (!pin && throw_t > 0.0f) {
            const std::int32_t tick_base = local.tick_base(netvars);
            preroll_ticks =
                std::clamp(after_throw_tick(throw_t, dt) - tick_base, 0, preroll_ticks);
        }
        if (preroll_ticks > 0) {
            const float max_wpn_spd =
                weapon_move_max_speed(local, weapon, weapon_info, netvars);
            core::Vec3 preroll_origin = origin;
            float preroll_view_z = view_z;
            simulate_windup_player_movement(local, cvars, trace, captured_cmd, dt, preroll_ticks,
                                            local.flags(netvars), max_wpn_spd, preroll_origin,
                                            velocity, preroll_view_z);
        }
    }

    const core::Vec3 eye{origin.x + view_off.x, origin.y + view_off.y, origin.z + view_z};
    const float throw_strength =
        (pin || throw_t > 0.0f) ? std::clamp(weapon.throw_strength(netvars), 0.0f, 1.0f) : 1.0f;
    const core::Vec3 aim_punch = local.aim_punch(netvars);
    const float recoil_scale = cvars.get_float("weapon_recoil_scale", 2.0f);

    out_launch = prepare_grenade_throw_impl(
        eye, velocity, engine_view_angles, aim_punch, throw_strength, weapon.throw_velocity(),
        recoil_scale, super_toss_enabled, /*zero_slow_movement=*/true, local.raw(), trace);
    return true;
}

void initialize(void** game_rules_ptr) noexcept {
    if (game_rules_ptr) {
        g_state.game_rules_ptr = game_rules_ptr;
    }
    if (!g_state.send_clantag) {
        // Verified in engine.dll 1.38.8.1 (RVA 0x8DAB0).
        const std::uintptr_t addr =
            engine::find_pattern("engine.dll", "53 56 57 8B DA 8B F9 FF 15");
        g_state.send_clantag = reinterpret_cast<SendClanTagFn>(addr);
    }
}

void on_game_event(const char* name, std::int32_t user_id, std::int32_t local_id) noexcept {
    if (!name) {
        return;
    }
    if (std::strcmp(name, "round_prestart") == 0) {
        g_state.buybot_bought_this_round = false;
        g_state.buybot_pending = ui::cfg_bool("k590");
        reset_grenade_state();
    } else if (std::strcmp(name, "round_start") == 0) {
        if (!g_state.buybot_bought_this_round) {
            g_state.buybot_pending = ui::cfg_bool("k590");
        }
    } else if (std::strcmp(name, "player_spawn") == 0) {
        if (user_id == local_id && !g_state.buybot_bought_this_round) {
            g_state.buybot_pending = ui::cfg_bool("k590");
        }
    } else if (std::strcmp(name, "player_death") == 0) {
        if (user_id == local_id) {
            g_state.buybot_bought_this_round = false;
            g_state.buybot_pending = false;
            reset_grenade_state();
        }
    } else if (std::strcmp(name, "round_end") == 0 ||
               std::strcmp(name, "cs_game_disconnected") == 0) {
        g_state.buybot_bought_this_round = false;
        g_state.buybot_pending = false;
        reset_grenade_state();
    }
}

// Skeet GrenadeCommandRuntime::phase1 + phase2 (grenade_command.cpp:87-124):
// captures movement command for windup preroll and locks Auto Nade Release command across windup.
void on_pre_prediction(const UtilityContext& ctx, sdk::UserCmd* cmd,
                       core::Vec3& in_out_wish_angles) noexcept {
    if (!cmd || !ctx.local.valid() || !ctx.netvars) {
        return;
    }

    {
        std::scoped_lock lock(g_state.grenade_mtx);
        g_state.captured_command = *cmd;
        g_state.captured_command.view_angles = in_out_wish_angles;
        if ((ctx.local.flags(*ctx.netvars) & kFlOnGround) == 0) {
            g_state.captured_command.forward_move = 0.0f;
            g_state.captured_command.side_move = 0.0f;
            g_state.captured_command.up_move = 0.0f;
        }
        g_state.captured_valid = true;
    }

    if (!ctx.active_weapon.valid() || !ctx.prediction) {
        return;
    }
    const std::int16_t def_idx = ctx.active_weapon.item_definition_index(*ctx.netvars);
    if (!auto_release_enabled_for_def(def_idx)) {
        return;
    }
    const auto* globals = ctx.prediction->globals();
    if (!globals || globals->interval_per_tick <= 0.0001f) {
        return;
    }

    const bool pin = ctx.active_weapon.pin_pulled(*ctx.netvars);
    const float throw_t = ctx.active_weapon.throw_time(*ctx.netvars);
    const std::int32_t tick_base = ctx.local.tick_base(*ctx.netvars);

    std::scoped_lock lock(g_state.grenade_mtx);
    if (!is_release_recent_locked(globals)) {
        return;
    }

    bool apply = false;
    if (!pin && throw_t > 0.0f) {
        apply = (tick_base <= after_throw_tick(throw_t, globals->interval_per_tick));
    }
    if (!apply && cmd->command_number != g_state.release_command_number) {
        if (cmd->command_number == g_state.release_command_number + 1 || pin ||
            !(throw_t > 0.0f) ||
            static_cast<float>(tick_base) * globals->interval_per_tick <= throw_t) {
            return;
        }
        apply = true;
    }
    if (!apply) {
        return;
    }

    cmd->buttons = g_state.released_command.buttons & ~(kInAttack | kInAttack2);
    cmd->forward_move = g_state.released_command.forward_move;
    cmd->side_move = g_state.released_command.side_move;
    cmd->view_angles.x = g_state.released_command.view_angles.x;
    cmd->view_angles.y = g_state.released_command.view_angles.y;
    in_out_wish_angles = g_state.released_command.view_angles;
}

// Skeet GrenadeCommandRuntime::phase7 (grenade_command.cpp:386-392):
// captures post-prediction player velocity and resets smoothed trajectory velocity on >100u origin jumps.
void on_post_create_move(const UtilityContext& ctx) noexcept {
    if (!ctx.local.valid() || !ctx.netvars) {
        return;
    }
    const core::Vec3 live_vel = ctx.local.velocity(*ctx.netvars);
    const core::Vec3 origin = ctx.local.origin(*ctx.netvars);

    std::scoped_lock lock(g_state.grenade_mtx);
    g_state.live_velocity = live_vel;
    const core::Vec3 delta{
        g_state.previous_origin.x - origin.x,
        g_state.previous_origin.y - origin.y,
        g_state.previous_origin.z - origin.z,
    };
    const float dist_sq = (delta.x * delta.x + delta.y * delta.y) + delta.z * delta.z;
    if (!g_state.velocity_initialized || dist_sq > 10000.0f) {
        g_state.trajectory_velocity = live_vel;
        g_state.velocity_initialized = true;
    }
    g_state.previous_origin = origin;
}

void update_frame_cvars(const engine::EngineClient& eng,
                        const engine::CvarManager& cvars) noexcept {
    set_hidden_cvars(cvars, ui::cfg_bool("k581"));
    set_console_filter(cvars, ui::cfg_bool("k583"));

    if (!ui::cfg_bool("k576") && g_state.clantag_was_enabled && g_state.send_clantag) {
        if (eng.is_in_game() && eng.is_connected()) {
            g_state.send_clantag("", "");
        }
        g_state.clantag_was_enabled = false;
        g_state.last_clantag_step = -1;
    }
}

void process_create_move(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept {
    if (!cmd || !ctx.local.valid()) {
        return;
    }

    process_clantag(ctx);
    process_buybot(ctx);

    if (!ctx.active_weapon.valid()) {
        return;
    }

    const bool extinguisher_busy = process_fire_extinguisher(ctx, cmd);
    if (!extinguisher_busy) {
        process_auto_nade_release(ctx, cmd);
        process_super_toss(ctx, cmd);
        process_fast_nade(ctx, cmd);
    }
    process_auto_pistol(ctx, cmd);
}

void shutdown(const engine::EngineClient& eng, const engine::CvarManager& cvars) noexcept {
    if (g_state.clantag_was_enabled && g_state.send_clantag && eng.is_in_game() &&
        eng.is_connected()) {
        g_state.send_clantag("", "");
    }
    g_state.clantag_was_enabled = false;
    g_state.last_clantag_step = -1;

    set_hidden_cvars(cvars, false);
    set_console_filter(cvars, false);
}

} // namespace primordial::misc
