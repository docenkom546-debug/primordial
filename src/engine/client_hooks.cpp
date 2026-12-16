#include "primordial/animation/animation.hpp"
#include "primordial/engine/client_hooks.hpp"
#include "primordial/engine/cvar.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/exploits.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/pattern_scan.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"
#include "primordial/engine/trace.hpp"
#include "primordial/lagcomp/lagcomp.hpp"
#include "primordial/misc/utility.hpp"
#include "primordial/movement/movement.hpp"
#include "primordial/rage/aimbot.hpp"
#include "primordial/rage/anti_aim.hpp"
#include "primordial/rage/autowall.hpp"
#include "primordial/render/dx9_hooks.hpp"
#include "primordial/resolver/resolver.hpp"
#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/ui/menu_window.hpp"
#include "primordial/visuals/visuals.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace primordial::engine {

namespace {

using CreateMoveFn = bool(__thiscall*)(void* ecx, float input_sample_time, sdk::UserCmd* cmd);
using LockCursorFn = void(__thiscall*)(void* ecx);
using UnlockCursorFn = void(__thiscall*)(void* ecx);
using FrameStageNotifyFn = void(__thiscall*)(void* ecx, int stage);
using OverrideViewFn = void(__thiscall*)(void* ecx, void* view_setup);
using GetViewModelFovFn = float(__thiscall*)(void* ecx);
using DoPostScreenSpaceEffectsFn = int(__thiscall*)(void* ecx, void* view_setup);
using FireEventClientSideFn = bool(__thiscall*)(void* ecx, void* game_event);
using PaintTraverseFn = void(__thiscall*)(void* ecx, std::uint32_t vgui_panel, bool force_repaint,
                                          bool allow_force);
using RetAddrCheckFn = bool(__thiscall*)(void* ecx, void* ret_addr);
using IsLoadoutAllowedFn = bool(__cdecl*)();

CreateMoveFn g_orig_create_move = nullptr;
LockCursorFn g_orig_lock_cursor = nullptr;
FrameStageNotifyFn g_orig_frame_stage_notify = nullptr;
OverrideViewFn g_orig_override_view = nullptr;
GetViewModelFovFn g_orig_get_viewmodel_fov = nullptr;
DoPostScreenSpaceEffectsFn g_orig_do_post_screen_effects = nullptr;
FireEventClientSideFn g_orig_fire_event_client_side = nullptr;
PaintTraverseFn g_orig_paint_traverse = nullptr;
visuals::DrawModelExecuteFn g_orig_draw_model_execute = nullptr;
RetAddrCheckFn g_orig_retaddr_client = nullptr;
RetAddrCheckFn g_orig_retaddr_engine = nullptr;
RetAddrCheckFn g_orig_retaddr_studio = nullptr;
RetAddrCheckFn g_orig_retaddr_material = nullptr;
IsLoadoutAllowedFn g_orig_is_loadout_allowed = nullptr;
EngineClient g_engine;
NetvarManager g_netvars;
CvarManager g_cvars;
EngineTrace g_trace;
EnginePrediction g_prediction;

bool __cdecl hk_is_loadout_allowed() {
    if (ui::cfg_bool("k578")) {
        return true;
    }
    return g_orig_is_loadout_allowed ? g_orig_is_loadout_allowed() : true;
}

// CS:GO 1.38.8.1 caller-range validator (bool __thiscall(void*, void* ret_addr), ret 4).
// Returning true keeps CreateMove/OverrideView/WorldToScreenMatrix/DrawModelExecute hooks
// from tripping CS:GO's silent jointeam / command lock when called from our module.
bool __fastcall hk_retaddr_check(void* /*ecx*/, void* /*edx*/, void* /*ret_addr*/) {
    return true;
}

void apply_rage_autostop(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                         const void* weapon_info, const core::Vec3& wish_angles,
                         sdk::UserCmd* cmd, bool crouch) noexcept {
    if (!cmd || !local.valid()) {
        return;
    }
    if (crouch) {
        cmd->buttons |= (1 << 2);
    }
    const core::Vec3 vel = local.velocity(g_netvars);
    const float speed2d = std::sqrt(vel.x * vel.x + vel.y * vel.y);
    float max_spd =
        (weapon.valid() && weapon_info)
            ? EnginePrediction::weapon_max_speed(weapon_info, weapon.weapon_mode(g_netvars))
            : 250.0f;
    if (crouch || (local.flags(g_netvars) & (1 << 1)) != 0) {
        max_spd *= 0.34f;
    }
    const float accurate_cap = std::max(15.0f, max_spd * 0.30f);
    if (speed2d > accurate_cap) {
        constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
        const float neg_yaw = std::atan2(-vel.y, -vel.x) * (180.0f / 3.14159265358979323846f);
        const float rel_rad = (wish_angles.y - neg_yaw) * kDegToRad;
        cmd->forward_move = std::cos(rel_rad) * 450.0f;
        cmd->side_move = std::sin(rel_rad) * 450.0f;
    } else {
        cmd->forward_move = 0.0f;
        cmd->side_move = 0.0f;
    }
}

void reset_gameplay_modules() noexcept {
    movement::reset_state();
    exploits::reset();
    anti_aim::reset_state();
    rage::aimbot::reset_state();
    animation::reset();
    lagcomp::reset();
    resolver::reset();
}

bool __fastcall hk_create_move(void* ecx, void* /*edx*/, float input_sample_time,
                               sdk::UserCmd* cmd) {
    const bool result = g_orig_create_move(ecx, input_sample_time, cmd);
    if (!g_engine.is_in_game()) {
        reset_gameplay_modules();
        return result;
    }
    if (!cmd || !cmd->command_number) {
        return result;
    }

    const sdk::PlayerEntity local(g_engine.get_client_entity(g_engine.get_local_player()));
    if (!local.valid() || local.health(g_netvars) <= 0) {
        reset_gameplay_modules();
        return result;
    }

    if (exploits::prepare_shifted_cmd(cmd)) {
        return false;
    }

    movement::MovementConfig cfg{};
    cfg.bunnyhop = ui::cfg_bool("k529");
    cfg.hop_chance = ui::cfg_float("k530", 50.0f);
    cfg.min_hops = static_cast<std::int32_t>(ui::cfg_float("k531", 2.0f));
    cfg.max_hops = static_cast<std::int32_t>(ui::cfg_float("k532", 2.0f));
    cfg.enforce_hop_limits = false;

    cfg.autostrafe = ui::cfg_bool("k533");
    cfg.strafe_smoothing = ui::cfg_float("k534", 50.0f);
    cfg.easy_strafe = ui::cfg_bool("k535");

    cfg.slow_walk = ui::cfg_key_active("k537");
    cfg.slow_walk_speed_pct = ui::cfg_float("k538", 50.0f);

    cfg.fast_stop = ui::cfg_bool("k539");
    cfg.infinite_duck_stamina = ui::cfg_bool("k540");
    cfg.edge_jump = ui::cfg_key_active("k542");
    cfg.sneak = ui::cfg_key_active("k544");
    cfg.edge_bug_helper = ui::cfg_key_active("k546");
    cfg.jump_bug = ui::cfg_key_active("k548");

    cfg.autopeek = ui::cfg_key_active("k12");
    cfg.autopeek_mode = ui::cfg_index("k13", 0);

    cfg.ladder_antiaim = ui::cfg_bool("k267");
    cfg.fast_ladder_move = ui::cfg_bool("k268");
    // Ragebot micro-slowdown only applies during active Ragebot engagement (not Always-On k2 idle movement).
    cfg.rage_micro_slowdown = false;
    cfg.fake_ducking = ui::cfg_key_active("k270");

    const sdk::WeaponEntity weapon(
        g_engine.get_client_entity_from_handle(local.active_weapon_handle(g_netvars)));
    const void* weapon_info =
        weapon.valid() ? g_prediction.get_weapon_info(weapon.item_definition_index(g_netvars))
                       : nullptr;

    core::Vec3 engine_va{};
    g_engine.get_view_angles(engine_va);

    movement::MovementContext ctx{};
    ctx.local = local;
    ctx.active_weapon = weapon;
    ctx.weapon_info = weapon_info;
    ctx.netvars = &g_netvars;
    ctx.cvars = &g_cvars;
    ctx.trace = &g_trace;
    ctx.prediction = &g_prediction;
    ctx.engine_view_angles = engine_va;

    core::Vec3 wish_angles = cmd->view_angles;

    misc::UtilityContext util_ctx{};
    util_ctx.local = local;
    util_ctx.active_weapon = weapon;
    util_ctx.weapon_info = weapon_info;
    util_ctx.eng = &g_engine;
    util_ctx.netvars = &g_netvars;
    util_ctx.cvars = &g_cvars;
    util_ctx.trace = &g_trace;
    util_ctx.prediction = &g_prediction;

    // 1. Pre-prediction backup (0x401a90c0)
    g_prediction.save_backup(local, g_netvars, cmd);

    const sdk::GlobalVarsBase* globals = g_prediction.globals();
    const float interval = globals ? globals->interval_per_tick : (1.0f / 64.0f);
    const float pre_server_time =
        static_cast<float>(local.tick_base(g_netvars)) * interval;
    const bool pre_can_fire =
        exploits::can_fire_weapon(local, weapon, weapon_info, pre_server_time);

    // 1b. Tickbase / Fakeduck pre-command setup (0x401EB590 / 0x401D1890)
    exploits::on_create_move_pre(local, weapon, weapon_info, cmd);

    // 2. Pre-prediction movement (0x401ad040) + Skeet grenade phase1/phase2 retention
    movement::process_pre_prediction(ctx, cfg, cmd, wish_angles);
    const core::Vec3 pre_phase2_angles = cmd->view_angles;
    misc::on_pre_prediction(util_ctx, cmd, wish_angles);
    const bool phase2_modified = (cmd->view_angles.x != pre_phase2_angles.x) ||
                                 (cmd->view_angles.y != pre_phase2_angles.y);

    // 3. Engine prediction tick + post-prediction movement / autopeek / grenade super-toss
    const bool holding_grenade =
        weapon.valid() &&
        ((weapon_info && EnginePrediction::weapon_type(weapon_info) == 9) ||
         misc::is_grenade_item(weapon.item_definition_index(g_netvars)));
    const bool need_nade_pred =
        holding_grenade &&
        (ui::cfg_bool("k586") || ui::cfg_bool("k460") || ui::cfg_bool("k600") ||
         ui::cfg_bool("k601") || ui::cfg_bool("k602"));
    const bool rage_enabled =
        !ui::get_menu_window().is_legit_mode() && ui::cfg_key_active("k2");
    const bool need_post_pred = cfg.slow_walk || cfg.edge_jump || cfg.edge_bug_helper ||
                                cfg.sneak || cfg.rage_micro_slowdown;
    if (need_post_pred || cfg.autopeek || need_nade_pred || rage_enabled) {
        // Predict using movement-fixed copy (Skeet prepare_prediction_command_copy) so autostrafe
        // wish_angles produce the exact server ProcessMovement velocity for super_toss / ragebot.
        sdk::UserCmd pred_cmd = *cmd;
        movement::fix_movement(pred_cmd.view_angles, wish_angles, &pred_cmd, ctx, false);
        if (local.move_type() == 2) {
            const bool pred_in_air =
                ((local.flags(g_netvars) & 1) == 0) || ((pred_cmd.buttons & 2) != 0);
            anti_aim::apply_leg_slide(&pred_cmd, pred_in_air);
        }
        g_prediction.repredict(local, g_netvars, &pred_cmd);
        cmd->random_seed = pred_cmd.random_seed;
        if (need_post_pred) {
            movement::process_post_prediction(ctx, cfg, cmd);
        }
    }

    // 5. Autopeek controller & breadcrumb retreat (0x401cede0)
    const float pre_ap_fwd = cmd->forward_move;
    const float pre_ap_side = cmd->side_move;
    const std::int32_t pre_ap_btns = cmd->buttons;
    const float pre_ap_wyaw = wish_angles.y;
    movement::process_autopeek(ctx, cfg, cmd, wish_angles);

    if (need_nade_pred &&
        (need_post_pred || cmd->forward_move != pre_ap_fwd || cmd->side_move != pre_ap_side ||
         cmd->buttons != pre_ap_btns || wish_angles.y != pre_ap_wyaw)) {
        sdk::UserCmd repred_cmd = *cmd;
        movement::fix_movement(repred_cmd.view_angles, wish_angles, &repred_cmd, ctx, false);
        if (local.move_type() == 2) {
            const bool repred_in_air =
                ((local.flags(g_netvars) & 1) == 0) || ((repred_cmd.buttons & 2) != 0);
            anti_aim::apply_leg_slide(&repred_cmd, repred_in_air);
        }
        g_prediction.repredict(local, g_netvars, &repred_cmd);
    }

    // 6. Ladder Antiaim & Fast Ladder Move (0x401ca340)
    const core::Vec3 pre_ladder_angles = cmd->view_angles;
    movement::process_ladder(ctx, cfg, cmd);
    const bool ladder_modified = (cmd->view_angles.x != pre_ladder_angles.x) ||
                                 (cmd->view_angles.y != pre_ladder_angles.y);

    // 6b. Misc Utility (Clantag, Fire Extinguisher, Auto Nade Release, Super Toss, Fast nade, Auto Pistol)
    const core::Vec3 pre_misc_angles = cmd->view_angles;
    misc::process_create_move(util_ctx, cmd);
    misc::on_post_create_move(util_ctx);
    const bool misc_modified = phase2_modified ||
                               (cmd->view_angles.x != pre_misc_angles.x) ||
                               (cmd->view_angles.y != pre_misc_angles.y);

    // 6c. Ragebot (Target Selection, Autowall, Hitscan, Hitchance, Resolver, Autostop)
    bool rage_modified = false;
    bool rage_fired = false;
    bool rage_should_autostop = false;
    bool rage_stop_crouch = false;
    if (rage_enabled && !ladder_modified && !misc_modified &&
        (!exploits::is_in_shift_burst() || exploits::is_followup_attack_cmd())) {
        rage::aimbot::AimbotContext aim_ctx{};
        aim_ctx.eng = &g_engine;
        aim_ctx.local = local;
        aim_ctx.active_weapon = weapon;
        aim_ctx.weapon_info = weapon_info;
        aim_ctx.netvars = &g_netvars;
        aim_ctx.cvars = &g_cvars;
        aim_ctx.prediction = &g_prediction;
        aim_ctx.camera_angles = engine_va;
        const float post_server_time =
            static_cast<float>(local.tick_base(g_netvars)) * interval;
        const bool post_can_fire =
            exploits::can_fire_weapon(local, weapon, weapon_info, post_server_time);
        aim_ctx.can_fire = post_can_fire;
        rage_modified = rage::aimbot::process_create_move(
            aim_ctx, cmd, rage_should_autostop, rage_stop_crouch);
        rage_fired = rage::aimbot::did_fire_shot();
        if (rage_should_autostop) {
            apply_rage_autostop(local, weapon, weapon_info, wish_angles, cmd, rage_stop_crouch);
        }
        if (rage_fired) {
            movement::notify_autopeek_shot();
        }
    }

    // 6d. Anti-Aim (Pitch, Yaw Base, Manual, Auto Direction, Anti-Knife, Body Lean, Desync base)
    anti_aim::AntiAimContext aa_ctx{};
    aa_ctx.eng = &g_engine;
    aa_ctx.local = local;
    aa_ctx.active_weapon = weapon;
    aa_ctx.weapon_info = weapon_info;
    aa_ctx.netvars = &g_netvars;
    aa_ctx.trace = &g_trace;
    aa_ctx.prediction = &g_prediction;
    aa_ctx.camera_angles = engine_va;
    aa_ctx.can_fire = pre_can_fire || exploits::is_followup_attack_cmd();
    aa_ctx.slow_walking = cfg.slow_walk;

    bool aa_modified = false;
    if (!ladder_modified && !misc_modified && !rage_fired) {
        aa_modified = anti_aim::process_create_move(aa_ctx, cmd);
    }

    // 7. Angle clamp & movement fixup (0x4048f78a + 0x401ac590)
    const float wish_fwd = cmd->forward_move;
    const float wish_side = cmd->side_move;
    const bool wish_moving =
        (std::fabs(wish_fwd) >= 1.1f || std::fabs(wish_side) >= 1.1f);
    movement::clamp_angles_and_move(cmd);
    movement::fix_movement(cmd->view_angles, wish_angles, cmd, ctx,
                           cfg.ladder_antiaim || cfg.fast_ladder_move);

    // 8. Fakelag / Break LC / Doubletap & Hideshots post-cmd trigger (0x401D2B30 / 0x401EBE30)
    // Run before prediction::end_frame so AA micromovement and local animations observe live predicted state.
    const bool shot_fired = rage_fired || exploits::is_followup_attack_cmd() ||
                            (pre_can_fire && ((cmd->buttons & (1 << 0)) != 0));
    exploits::on_create_move_post(local, weapon, weapon_info, cmd, shot_fired);
    const bool send_packet = exploits::get_send_packet();

    core::Vec3 anim_real_angles = cmd->view_angles;
    core::Vec3 anim_fake_angles = cmd->view_angles;
    if (aa_modified) {
        const bool desync_changed = anti_aim::apply_desync_post(
            aa_ctx, cmd, send_packet, anim_real_angles, anim_fake_angles);
        if (desync_changed) {
            if (wish_moving) {
                // Restore pre-fix wish movement before transforming from wish_angles to final desync yaw.
                cmd->forward_move = wish_fwd;
                cmd->side_move = wish_side;
                movement::clamp_angles_and_move(cmd);
                movement::fix_movement(cmd->view_angles, wish_angles, cmd, ctx,
                                       cfg.ladder_antiaim || cfg.fast_ladder_move);
            } else {
                movement::clamp_angles_and_move(cmd);
            }
        }
        if (local.move_type() == 2) {
            const std::int32_t pre_leg_buttons = cmd->buttons;
            const bool in_air = ((local.flags(g_netvars) & 1) == 0) || ((cmd->buttons & 2) != 0);
            anti_aim::apply_leg_slide(cmd, in_air);
            const bool buttons_changed = (cmd->buttons != pre_leg_buttons);
            if (desync_changed || wish_moving || buttons_changed) {
                g_prediction.repredict(local, g_netvars, cmd);
            }
        } else if (desync_changed || wish_moving) {
            g_prediction.repredict(local, g_netvars, cmd);
        }
        exploits::resync_verified_cmd(cmd);
    } else if (local.move_type() == 2) {
        const std::int32_t pre_leg_buttons = cmd->buttons;
        const bool in_air = ((local.flags(g_netvars) & 1) == 0) || ((cmd->buttons & 2) != 0);
        anti_aim::apply_leg_slide(cmd, in_air);
        if (cmd->buttons != pre_leg_buttons) {
            g_prediction.repredict(local, g_netvars, cmd);
            exploits::resync_verified_cmd(cmd);
        }
    }
    anti_aim::on_post_create_move(cmd->view_angles, send_packet, aa_modified);

    animation::LocalPredState pred_anim{};
    pred_anim.origin = local.origin(g_netvars);
    pred_anim.velocity = local.velocity(g_netvars);
    pred_anim.flags = local.flags(g_netvars);
    pred_anim.duck_amount = local.duck_amount(g_netvars);
    pred_anim.sim_time = static_cast<float>(local.tick_base(g_netvars)) * interval;

    // 9. End prediction frame first so RestoreEntityToPredictedFrame does not clobber animation state.
    g_prediction.end_frame(local, g_netvars);
    animation::on_local_create_move_end(local, cmd, send_packet, anim_real_angles,
                                        anim_fake_angles, pred_anim);
    resolver::on_frame_end_check_misses();

    return (ladder_modified || misc_modified || rage_modified || aa_modified) ? false : result;
}

void __fastcall hk_lock_cursor(void* ecx, void* /*edx*/) {
    if (render::is_menu_open()) {
        void** vtable = *reinterpret_cast<void***>(ecx);
        if (vtable && vtable[66]) {
            reinterpret_cast<UnlockCursorFn>(vtable[66])(ecx);
            return;
        }
    }
    g_orig_lock_cursor(ecx);
}

void __fastcall hk_frame_stage_notify(void* ecx, void* /*edx*/, int stage) {
    visuals::apply_frame_stage(stage);
    g_orig_frame_stage_notify(ecx, stage);
    if (g_engine.is_in_game()) {
        const sdk::PlayerEntity local(g_engine.get_client_entity(g_engine.get_local_player()));
        if (stage == 4) { // FRAME_NET_UPDATE_END
            lagcomp::on_net_update_end(local);
        } else if (stage == 5) { // FRAME_RENDER_START
            animation::on_frame_render_start(local);
        }
    }
    visuals::apply_frame_stage_post(stage);
}

void __fastcall hk_override_view(void* ecx, void* /*edx*/, void* view_setup) {
    visuals::on_override_view_pre();
    g_orig_override_view(ecx, view_setup);
    visuals::on_override_view(view_setup);
}

float __fastcall hk_get_viewmodel_fov(void* ecx, void* /*edx*/) {
    const float base = g_orig_get_viewmodel_fov(ecx);
    return visuals::on_get_viewmodel_fov(base);
}

int __fastcall hk_do_post_screen_effects(void* ecx, void* /*edx*/, void* view_setup) {
    const bool restore_scoped = visuals::on_do_post_screen_space_effects();
    const int result = g_orig_do_post_screen_effects(ecx, view_setup);
    visuals::on_do_post_screen_space_effects_post(restore_scoped);
    return result;
}

bool __fastcall hk_fire_event_client_side(void* ecx, void* /*edx*/, void* game_event) {
    if (game_event) {
        void** vtable = *reinterpret_cast<void***>(game_event);
        if (vtable && vtable[1] && vtable[6]) {
            using GetNameFn = const char*(__thiscall*)(void*);
            using GetIntFn = std::int32_t(__thiscall*)(void*, const char*, std::int32_t);
            const char* name = reinterpret_cast<GetNameFn>(vtable[1])(game_event);
            if (name) {
                const std::int32_t local_id = g_engine.get_local_player();
                const std::int32_t uid =
                    reinterpret_cast<GetIntFn>(vtable[6])(game_event, "userid", 0);
                const std::int32_t event_player = g_engine.get_player_for_user_id(uid);
                misc::on_game_event(name, event_player, local_id);

                if (std::strcmp(name, "round_start") == 0) {
                    movement::reset_state();
                    exploits::reset();
                    anti_aim::reset_state();
                    rage::aimbot::reset_state();
                    animation::reset();
                    lagcomp::reset();
                    resolver::reset();
                } else if (std::strcmp(name, "player_spawn") == 0) {
                    if (event_player == local_id) {
                        movement::on_autopeek_spawn();
                        exploits::reset();
                    }
                } else if (std::strcmp(name, "player_death") == 0) {
                    if (event_player == local_id) {
                        movement::reset_autopeek_origin_flag();
                        exploits::reset();
                        anti_aim::reset_state();
                        rage::aimbot::reset_state();
                        animation::reset();
                        resolver::reset();
                    }
                }
            }
        }
    }
    visuals::on_fire_event_client_side(game_event);
    return g_orig_fire_event_client_side(ecx, game_event);
}

void __fastcall hk_paint_traverse(void* ecx, void* /*edx*/, std::uint32_t vgui_panel,
                                  bool force_repaint, bool allow_force) {
    if (ecx) {
        void** vtable = *reinterpret_cast<void***>(ecx);
        if (vtable && vtable[36]) {
            using GetNameFn = const char*(__thiscall*)(void*, std::uint32_t);
            const char* name = reinterpret_cast<GetNameFn>(vtable[36])(ecx, vgui_panel);
            if (name && visuals::should_skip_panel(name)) {
                return;
            }
            if (name && std::strcmp(name, "MatSystemTopPanel") == 0) {
                misc::update_frame_cvars(g_engine, g_cvars);
            }
        }
    }
    g_orig_paint_traverse(ecx, vgui_panel, force_repaint, allow_force);
}

void __fastcall hk_draw_model_execute(void* ecx, void* /*edx*/, void* ctx, const void* state,
                                      const void* info, void* bone_to_world) {
    if (visuals::on_draw_model_execute(ecx, ctx, state, info, bone_to_world,
                                       g_orig_draw_model_execute)) {
        return;
    }
    g_orig_draw_model_execute(ecx, ctx, state, info, bone_to_world);
}

void* resolve_client_mode(void* base_client) noexcept {
    if (!base_client) {
        return nullptr;
    }
    void** vtable = *reinterpret_cast<void***>(base_client);
    if (!vtable || !vtable[10]) {
        return nullptr;
    }
    const auto hud_process_input = reinterpret_cast<std::uintptr_t>(vtable[10]);
    void*** client_mode_ptr = *reinterpret_cast<void****>(hud_process_input + 0x5);
    return client_mode_ptr ? *client_mode_ptr : nullptr;
}

} // namespace

bool install_client_hooks(HookManager& hooks) noexcept {
    // Hook CS:GO 1.38.8.1 module-range validators before enabling any engine hooks.
    // Verified across client.dll (0x7CDC30), engine.dll (0x2BD710),
    // studiorender.dll (0x57830), and materialsystem.dll (0x58380).
    constexpr const char* kRangeValidatorSig =
        "55 8B EC 56 8B F1 33 C0 57 8B 7D 08 8B 8E 80 02 00 00";
    struct RetAddrTarget {
        const char* label;
        const char* module;
        RetAddrCheckFn* orig;
    };
    const RetAddrTarget retaddr_targets[] = {
        {"client::RetAddrRangeValidator", "client.dll", &g_orig_retaddr_client},
        {"engine::RetAddrRangeValidator", "engine.dll", &g_orig_retaddr_engine},
        {"studiorender::RetAddrRangeValidator", "studiorender.dll", &g_orig_retaddr_studio},
        {"materialsystem::RetAddrRangeValidator", "materialsystem.dll", &g_orig_retaddr_material},
    };
    for (const auto& t : retaddr_targets) {
        if (const std::uintptr_t addr = find_pattern(t.module, kRangeValidatorSig); addr != 0) {
            hooks.add_hook(t.label, reinterpret_cast<void*>(addr),
                           reinterpret_cast<void*>(&hk_retaddr_check),
                           reinterpret_cast<void**>(t.orig));
        }
    }

    void* base_client = get_interface("client.dll", "VClient018");
    g_engine.initialize();
    g_cvars.initialize();
    g_trace.initialize();
    g_prediction.initialize();
    if (base_client) {
        g_netvars.initialize(base_client);
    }
    void* client_mode = resolve_client_mode(base_client);
    if (!client_mode) {
        return false;
    }

    void** cm_vtable = *reinterpret_cast<void***>(client_mode);
    if (!cm_vtable) {
        return false;
    }

    if (!hooks.add_hook("IClientMode::CreateMove", cm_vtable[24],
                          reinterpret_cast<void*>(&hk_create_move),
                          reinterpret_cast<void**>(&g_orig_create_move))) {
        return false;
    }

    if (cm_vtable[18]) {
        hooks.add_hook("IClientMode::OverrideView", cm_vtable[18],
                       reinterpret_cast<void*>(&hk_override_view),
                       reinterpret_cast<void**>(&g_orig_override_view));
    }

    if (cm_vtable[35]) {
        hooks.add_hook("IClientMode::GetViewModelFOV", cm_vtable[35],
                       reinterpret_cast<void*>(&hk_get_viewmodel_fov),
                       reinterpret_cast<void**>(&g_orig_get_viewmodel_fov));
    }

    if (cm_vtable[44]) {
        hooks.add_hook("IClientMode::DoPostScreenSpaceEffects", cm_vtable[44],
                       reinterpret_cast<void*>(&hk_do_post_screen_effects),
                       reinterpret_cast<void**>(&g_orig_do_post_screen_effects));
    }

    if (void* surface = get_interface("vguimatsurface.dll", "VGUI_Surface031")) {
        void** surf_vtable = *reinterpret_cast<void***>(surface);
        if (surf_vtable && surf_vtable[67]) {
            hooks.add_hook("ISurface::LockCursor", surf_vtable[67],
                           reinterpret_cast<void*>(&hk_lock_cursor),
                           reinterpret_cast<void**>(&g_orig_lock_cursor));
        }
    }

    visuals::initialize(base_client);

    void** game_rules_ptr = nullptr;
    if (const std::uintptr_t loadout_addr =
            find_pattern("client.dll", "8B 0D ? ? ? ? 53 B3 01 85 C9");
        loadout_addr != 0) {
        game_rules_ptr =
            *reinterpret_cast<void***>(loadout_addr + 2);
        hooks.add_hook("CCSGameRules::IsLoadoutAllowed",
                       reinterpret_cast<void*>(loadout_addr),
                       reinterpret_cast<void*>(&hk_is_loadout_allowed),
                       reinterpret_cast<void**>(&g_orig_is_loadout_allowed));
    }
    misc::initialize(game_rules_ptr);
    exploits::initialize(hooks, base_client, g_engine, g_netvars, g_cvars,
                         g_prediction, g_trace, game_rules_ptr);
    animation::initialize(hooks, g_engine, g_netvars, g_prediction);
    lagcomp::initialize(g_engine, g_netvars, g_cvars, g_prediction, g_trace);
    rage::autowall::initialize(g_netvars, g_cvars, g_trace);

    if (base_client) {
        void** client_vtable = *reinterpret_cast<void***>(base_client);
        if (client_vtable && client_vtable[37]) {
            hooks.add_hook("IBaseClientDLL::FrameStageNotify", client_vtable[37],
                           reinterpret_cast<void*>(&hk_frame_stage_notify),
                           reinterpret_cast<void**>(&g_orig_frame_stage_notify));
        }
    }

    if (void* model_render = get_interface("engine.dll", "VEngineModel016")) {
        void** mr_vtable = *reinterpret_cast<void***>(model_render);
        if (mr_vtable && mr_vtable[21]) {
            hooks.add_hook("IVModelRender::DrawModelExecute", mr_vtable[21],
                           reinterpret_cast<void*>(&hk_draw_model_execute),
                           reinterpret_cast<void**>(&g_orig_draw_model_execute));
        }
    }

    if (void* event_mgr = get_interface("engine.dll", "GAMEEVENTSMANAGER002")) {
        void** ev_vtable = *reinterpret_cast<void***>(event_mgr);
        if (ev_vtable && ev_vtable[9]) {
            hooks.add_hook("IGameEventManager2::FireEventClientSide", ev_vtable[9],
                           reinterpret_cast<void*>(&hk_fire_event_client_side),
                           reinterpret_cast<void**>(&g_orig_fire_event_client_side));
        }
    }

    if (void* panel = get_interface("vgui2.dll", "VGUI_Panel009")) {
        void** panel_vtable = *reinterpret_cast<void***>(panel);
        if (panel_vtable && panel_vtable[41]) {
            hooks.add_hook("IPanel::PaintTraverse", panel_vtable[41],
                           reinterpret_cast<void*>(&hk_paint_traverse),
                           reinterpret_cast<void**>(&g_orig_paint_traverse));
        }
    }

    return true;
}

void shutdown_client_hooks() noexcept {
    rage::aimbot::reset_state();
    resolver::reset();
    rage::autowall::shutdown();
    lagcomp::shutdown();
    animation::shutdown();
    exploits::shutdown();
    misc::shutdown(g_engine, g_cvars);
    visuals::shutdown();
}

const EngineClient& get_engine() noexcept {
    return g_engine;
}

const NetvarManager& get_netvars() noexcept {
    return g_netvars;
}

const CvarManager& get_cvars() noexcept {
    return g_cvars;
}

const EnginePrediction& get_prediction() noexcept {
    return g_prediction;
}

const EngineTrace& get_trace() noexcept {
    return g_trace;
}

} // namespace primordial::engine
