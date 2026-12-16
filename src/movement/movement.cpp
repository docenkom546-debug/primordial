#include "primordial/movement/movement.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

namespace primordial::movement {

namespace {

// ============================================================================
// Verified Binary & Engine Constants (primordial.bin + client.dll 1.38.8.1)
// ============================================================================
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = 0.017453292519943295f;
constexpr float kRadToDeg = 57.2957763671875f; // 0x42652EE0 (0x40656C70 + 0x48)
constexpr float kNormEps = 1.1920929e-7f;
constexpr float kMaxMove = 450.0f;
constexpr float kMaxUpMove = 320.0f;

constexpr std::int32_t kInAttack = (1 << 0);
constexpr std::int32_t kInJump = (1 << 1);
constexpr std::int32_t kInDuck = (1 << 2);
constexpr std::int32_t kInForward = (1 << 3);
constexpr std::int32_t kInBack = (1 << 4);
constexpr std::int32_t kInMoveLeft = (1 << 9);
constexpr std::int32_t kInMoveRight = (1 << 10);
constexpr std::int32_t kInSpeed = (1 << 17);
constexpr std::int32_t kInBullrush = (1 << 22);
constexpr std::int32_t kMoveKeyMask = (kInForward | kInBack | kInMoveLeft | kInMoveRight); // 0x618

constexpr std::int32_t kFlOnGround = (1 << 0);
constexpr std::int32_t kFlDucking = (1 << 1);
constexpr std::int32_t kFlFrozen = (1 << 6);

constexpr std::uint8_t kMoveTypeNoClip = 8;
constexpr std::uint8_t kMoveTypeLadder = 9;
constexpr std::uint8_t kMoveTypeObserver = 10;

constexpr std::int32_t kWeaponTypeGrenade = 9;

// Slow Walk & Edge movement constants (0x401acde0 / 0x401ad570 / 0x401ad8b0)
constexpr float kSlowWalkSpeedMultiplier = 0.33f; // 0x3EA8F5C3 (0x406522C4)
constexpr float kMicroSlowdownCapOffset = 20.0f;  // 0x40640D9C + 0x24
constexpr float kMicroSlowdownStepFree = 7.0f;    // 0x40646DE0 + 0x08
constexpr float kMicroSlowdownStepSlow = 5.0f;    // 0x40640D9C + 0x08
constexpr std::int32_t kEdgeBugLookaheadTicks = 6;

// Autopeek constants (0x401ce420 / 0x401ceaf0 / 0x4048bb00)
constexpr float kAutopeekTraceZOffset = 32.0f;    // 0x40640DCC
constexpr float kAutopeekArrivalDist = 2.0f;
constexpr float kAutopeekClearTrailDist = 10.0f;
constexpr float kAutopeekStopTargetDist = 4.0f;
constexpr std::int32_t kAutopeekMaxStopTicks = 16;

// Persistent cross-tick state (mirrors dword_40C92968 movement fields)
struct MovementState {
    // Bunnyhop
    std::int32_t hops_count{0};
    bool need_release_jump{false};
    bool rolled_for_air{false};
    bool roll_result{false};

    // Autostrafer (Skeet air_steering.cpp + easy_strafe.cpp state)
    std::int32_t easy_prev_buttons{0};
    std::int32_t easy_suppressed_buttons{0};
    bool strafe_flip{false};

    // Autopeek
    bool ap_key_latched{false};
    bool ap_active{false};
    bool ap_should_retreat{false};
    bool ap_wait_release{false};
    bool ap_shot_triggered{false};
    bool ap_reset_origin{false};
    std::int32_t ap_shot_tick{0};
    core::Vec3 ap_start_origin{};
    core::Vec3 ap_last_clear_pos{};
    std::vector<core::Vec3> ap_breadcrumbs{};

    // RNG for Hop Chance
    std::mt19937 rng{0x5052494Du};
};

MovementState g_state{};

[[nodiscard]] float normalize_angle(float angle) noexcept {
    while (angle < -180.0f) {
        angle += 360.0f;
    }
    while (angle > 180.0f) {
        angle -= 360.0f;
    }
    return angle;
}

[[nodiscard]] float length_2d(const core::Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

[[nodiscard]] float length_3d(const core::Vec3& v) noexcept {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

[[nodiscard]] float normalize_2d_inplace(core::Vec3& v) noexcept {
    const float len = length_2d(v);
    if (len > 0.0f) {
        v.x /= len;
        v.y /= len;
    } else {
        v.x = 0.0f;
        v.y = 0.0f;
    }
    v.z = 0.0f;
    return len;
}

[[nodiscard]] float normalize_3d_inplace(core::Vec3& v) noexcept {
    const float len = length_3d(v);
    if (len > 0.0f) {
        v.x /= len;
        v.y /= len;
        v.z /= len;
    } else {
        v = {};
    }
    return len;
}

// Reconstructed from 0x4013e4e0 / 0x401ac590.
void angle_vectors(const core::Vec3& angles, core::Vec3* forward, core::Vec3* right,
                   core::Vec3* up) noexcept {
    const float pitch_rad = angles.x * kDegToRad;
    const float yaw_rad = angles.y * kDegToRad;
    const float roll_rad = angles.z * kDegToRad;

    const float sp = std::sin(pitch_rad);
    const float cp = std::cos(pitch_rad);
    const float sy = std::sin(yaw_rad);
    const float cy = std::cos(yaw_rad);
    const float sr = std::sin(roll_rad);
    const float cr = std::cos(roll_rad);

    if (forward) {
        forward->x = cp * cy;
        forward->y = cp * sy;
        forward->z = -sp;
    }
    if (right) {
        right->x = -1.0f * sr * sp * cy + -1.0f * cr * -sy;
        right->y = -1.0f * sr * sp * sy + -1.0f * cr * cy;
        right->z = -1.0f * sr * cp;
    }
    if (up) {
        up->x = cr * sp * cy + -sr * -sy;
        up->y = cr * sp * sy + -sr * cy;
        up->z = cr * cp;
    }
}

// Reconstructed from 0x401831a0 (VectorAngles).
void vector_angles(const core::Vec3& forward, core::Vec3& out_angles) noexcept {
    if (forward.x == 0.0f && forward.y == 0.0f) {
        out_angles.x = (forward.z > 0.0f) ? 270.0f : 90.0f;
        out_angles.y = 0.0f;
        out_angles.z = 0.0f;
        return;
    }

    float yaw = std::atan2(forward.y, forward.x) * (180.0f / kPi);
    if (yaw < 0.0f) {
        yaw += 360.0f;
    }

    const float hyp = std::sqrt(forward.x * forward.x + forward.y * forward.y);
    float pitch = std::atan2(-forward.z, hyp) * (180.0f / kPi);
    if (pitch < 0.0f) {
        pitch += 360.0f;
    }

    out_angles.x = pitch;
    out_angles.y = yaw;
    out_angles.z = 0.0f;
}

[[nodiscard]] std::int32_t random_int(std::int32_t min_val, std::int32_t max_val) noexcept {
    if (min_val >= max_val) {
        return min_val;
    }
    std::uniform_int_distribution<std::int32_t> dist(min_val, max_val);
    return dist(g_state.rng);
}

// Reconstructed from 0x401ad8b0: solves single-tick friction + acceleration/counter-strafe
// to bring horizontal velocity to `target_speed`.
void adjust_velocity_to_speed(float target_speed, bool repredict, const MovementContext& ctx,
                              sdk::UserCmd* cmd) noexcept {
    if (!ctx.local.valid() || !ctx.netvars || !ctx.cvars || !ctx.prediction || !cmd) {
        return;
    }

    const auto& backup = ctx.prediction->pre_backup();
    const auto* gv = ctx.prediction->globals();
    if (!backup.valid || !gv) {
        return;
    }

    if (target_speed > 0.0f) {
        cmd->forward_move = backup.forward_move;
        cmd->side_move = backup.side_move;
        cmd->up_move = backup.up_move;
        if (repredict) {
            ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
        }
    }

    const float sv_friction = ctx.cvars->sv_friction();
    const float sv_stopspeed = ctx.cvars->sv_stopspeed();
    const float surface_friction = ctx.local.surface_friction();

    const float pre_speed = length_2d(backup.velocity);
    float drop = 0.0f;
    if (pre_speed >= 0.1f) {
        const float control = std::max(sv_stopspeed, pre_speed);
        drop = sv_friction * surface_friction * control * gv->interval_per_tick;
    }
    const float post_friction_speed = std::max(0.0f, pre_speed - drop);

    core::Vec3 friction_vel = backup.velocity;
    if (post_friction_speed != pre_speed && pre_speed > 0.0f) {
        const float ratio = post_friction_speed / pre_speed;
        friction_vel.x *= ratio;
        friction_vel.y *= ratio;
        friction_vel.z = 0.0f;
    } else {
        friction_vel.z = 0.0f;
    }

    const float friction_len = length_2d(friction_vel);
    const core::Vec3 cur_vel = ctx.local.velocity(*ctx.netvars);
    const float cur_speed = length_2d(cur_vel);

    if (friction_len <= target_speed) {
        const float move_len = std::sqrt(backup.forward_move * backup.forward_move +
                                         backup.side_move * backup.side_move);
        if (cur_speed > target_speed && move_len > 0.0f) {
            core::Vec3 fwd{};
            core::Vec3 right{};
            angle_vectors(core::Vec3{0.0f, ctx.engine_view_angles.y, 0.0f}, &fwd, &right, nullptr);
            fwd.z = 0.0f;
            right.z = 0.0f;

            core::Vec3 wish_vel{
                fwd.x * backup.forward_move + right.x * backup.side_move,
                fwd.y * backup.forward_move + right.y * backup.side_move,
                0.0f,
            };
            const float wish_len = normalize_3d_inplace(wish_vel);
            float out_fwd = 0.0f;
            float out_side = 0.0f;
            if (wish_len > 0.0f) {
                const float proj = friction_vel.x * wish_vel.x + friction_vel.y * wish_vel.y;
                const float needed = proj + (target_speed - friction_len);
                if (needed > 0.0f) {
                    core::Vec3 move_dir{backup.forward_move, backup.side_move, 0.0f};
                    (void)normalize_2d_inplace(move_dir);
                    out_fwd = move_dir.x * needed;
                    out_side = move_dir.y * needed;
                }
            }
            cmd->forward_move = out_fwd;
            cmd->side_move = out_side;
        }
    } else {
        core::Vec3 vel_angles{};
        vector_angles(friction_vel, vel_angles);
        const float delta_yaw = (ctx.engine_view_angles.y - vel_angles.y) * kDegToRad;
        cmd->forward_move = std::cos(delta_yaw) * -kMaxMove;
        cmd->side_move = std::sin(delta_yaw) * -kMaxMove;
    }

    const float duck = ctx.local.duck_amount(*ctx.netvars);
    const float duck_scale = ((duck * 0.34f) + 1.0f) - duck;
    if (duck_scale > 0.0f) {
        cmd->forward_move /= duck_scale;
        cmd->side_move /= duck_scale;
    }

    if (repredict) {
        ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
    }
}

// Ported directly from Skeet:
// - src/movement/easy_strafe.cpp (opposite-key suppression)
// - src/movement/steering_math.cpp (project_movement_heading with horizontal basis normalization)
// - src/movement/normalized_air_final.cpp (live_steering_angles + finish_normalized_air_strafe)
void process_easy_strafe_skeet(sdk::UserCmd* cmd, bool enabled) noexcept {
    const std::int32_t original = cmd->buttons;
    if (enabled) {
        const std::int32_t current = cmd->buttons & kMoveKeyMask;
        const std::int32_t pressed = (g_state.easy_prev_buttons ^ current) & current;
        std::int32_t suppressed = g_state.easy_suppressed_buttons;
        const auto update = [&](std::int32_t key, std::int32_t opposite) noexcept {
            if (pressed & key) {
                suppressed = (suppressed & ~key) | opposite;
            } else if (!(current & key)) {
                suppressed &= ~opposite;
            }
        };
        update(kInMoveLeft, kInMoveRight);
        update(kInMoveRight, kInMoveLeft);
        update(kInForward, kInBack);
        update(kInBack, kInForward);
        g_state.easy_suppressed_buttons = suppressed;
        cmd->buttons &= ~suppressed;

        if ((cmd->buttons & (kInMoveLeft | kInMoveRight)) != (kInMoveLeft | kInMoveRight)) {
            if (cmd->buttons & kInMoveLeft) {
                const float mag = std::fabs(cmd->side_move);
                cmd->side_move = -(mag == 0.0f ? kMaxMove : mag);
            } else if (cmd->buttons & kInMoveRight) {
                const float mag = std::fabs(cmd->side_move);
                cmd->side_move = (mag == 0.0f ? kMaxMove : mag);
            }
        }
        if ((cmd->buttons & (kInForward | kInBack)) != (kInForward | kInBack)) {
            if (cmd->buttons & kInForward) {
                const float mag = std::fabs(cmd->forward_move);
                cmd->forward_move = (mag == 0.0f ? kMaxMove : mag);
            } else if (cmd->buttons & kInBack) {
                const float mag = std::fabs(cmd->forward_move);
                cmd->forward_move = -(mag == 0.0f ? kMaxMove : mag);
            }
        }
    } else {
        g_state.easy_suppressed_buttons = 0;
    }
    g_state.easy_prev_buttons = original;
}

void autostrafe_run(const MovementContext& ctx, const MovementConfig& cfg, sdk::UserCmd* cmd,
                    core::Vec3& in_out_wish_angles) noexcept {
    process_easy_strafe_skeet(cmd, cfg.autostrafe && cfg.easy_strafe);

    if (!cfg.autostrafe) {
        return;
    }
    if (ctx.local.water_level() >= 2) {
        return;
    }
    if (cmd->buttons & kInSpeed) {
        return;
    }
    if (cfg.slow_walk) {
        return;
    }
    const std::int32_t flags = ctx.local.flags(*ctx.netvars);
    const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
    const float speed_2d = length_2d(vel);
    const bool on_ground = (flags & kFlOnGround) != 0;
    // Skeet release_command.cpp:77-85: run air-strafe both in air and on jump takeoff tick
    // (when CheckJumpButton clears FL_ONGROUND and AirMove executes on the same tick).
    if (on_ground) {
        if (!(cmd->buttons & kInJump) || speed_2d < 2.0f) {
            return;
        }
    }

    const float fwd_in = cmd->forward_move;
    const float side_in = cmd->side_move;

    // Project WASD input onto horizontally-normalized basis (Skeet project_movement_heading)
    float wish_yaw = cmd->view_angles.y;
    if (fwd_in != 0.0f || side_in != 0.0f) {
        core::Vec3 fwd{};
        core::Vec3 right{};
        angle_vectors(cmd->view_angles, &fwd, &right, nullptr);
        (void)normalize_2d_inplace(fwd);
        (void)normalize_2d_inplace(right);
        const float wish_x = fwd.x * fwd_in + right.x * side_in;
        const float wish_y = fwd.y * fwd_in + right.y * side_in;
        if (wish_x != 0.0f || wish_y != 0.0f) {
            wish_yaw = std::atan2(wish_y, wish_x) * kRadToDeg;
        }
    } else if (speed_2d < 5.0f) {
        return;
    }

    // Low-speed launch boost: push full forward along wish_yaw instead of oscillating
    if (speed_2d < 30.0f) {
        cmd->forward_move = kMaxMove;
        cmd->side_move = 0.0f;
        in_out_wish_angles.x = std::clamp(normalize_angle(cmd->view_angles.x), -89.0f, 89.0f);
        in_out_wish_angles.y = normalize_angle(wish_yaw);
        in_out_wish_angles.z = std::clamp(cmd->view_angles.z, -50.0f, 50.0f);
        return;
    }

    // 1:1 Skeet air_steering.cpp smoothing curve + full-gain straight strafing:
    // - Low smoothing (0%): correction = 4 * ideal_step (~13.5 deg at 250 u/s) -> instant tight turns.
    // - High smoothing (100%): correction = 0 deg -> pure vel_yaw +- 90 deg max speed gain.
    const float vel_yaw = std::atan2(vel.y, vel.x) * kRadToDeg;
    const float ideal_step = std::min(90.0f, 845.5f / (speed_2d + kNormEps));
    const float delta = normalize_angle(wish_yaw - vel_yaw);
    const float smoothing = std::clamp(cfg.strafe_smoothing, 0.0f, 100.0f);
    const float correction = (100.0f - smoothing) * 0.02f * (ideal_step + ideal_step);

    float out_yaw = vel_yaw;
    float out_side = kMaxMove;
    if (std::fabs(delta) > 170.0f && speed_2d > 80.0f) {
        // 180 deg reversal: lock consistent left turn at Skeet correction angle
        out_yaw = vel_yaw + correction;
        out_side = -kMaxMove;
    } else if (delta > std::max(correction, 2.0f) && speed_2d > 80.0f) {
        out_yaw = vel_yaw + correction;
        out_side = -kMaxMove;
    } else if (delta < -std::max(correction, 2.0f) && speed_2d > 80.0f) {
        out_yaw = vel_yaw - correction;
        out_side = kMaxMove;
    } else if (delta > 2.0f) {
        out_yaw = vel_yaw;
        out_side = -kMaxMove;
    } else if (delta < -2.0f) {
        out_yaw = vel_yaw;
        out_side = kMaxMove;
    } else {
        // Straight line: pure +-90 deg relative to velocity (full 30 u/s gain every tick)
        out_yaw = vel_yaw;
        out_side = g_state.strafe_flip ? -kMaxMove : kMaxMove;
        g_state.strafe_flip = !g_state.strafe_flip;
    }

    cmd->forward_move = 0.0f;
    cmd->side_move = out_side;
    in_out_wish_angles.x = std::clamp(normalize_angle(cmd->view_angles.x), -89.0f, 89.0f);
    in_out_wish_angles.y = normalize_angle(out_yaw);
    in_out_wish_angles.z = std::clamp(cmd->view_angles.z, -50.0f, 50.0f);
}

// Reconstructed from 0x401ad570: periodic 8th-tick Ragebot micro-slowdown when near max weapon speed.
void process_micro_slowdown(const MovementContext& ctx, const MovementConfig& cfg,
                            sdk::UserCmd* cmd) noexcept {
    if (!cfg.rage_micro_slowdown || !ctx.active_weapon.valid() || !ctx.weapon_info || !cmd) {
        return;
    }
    if (ctx.local.duck_amount(*ctx.netvars) > 0.0f) {
        return;
    }

    const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
    const float speed_2d = length_2d(vel);
    if (!cfg.slow_walk) {
        if (speed_2d <= 110.0f) {
            return;
        }
    } else {
        if (speed_2d < 30.0f) {
            return;
        }
    }

    const auto& backup = ctx.prediction->pre_backup();
    if (!backup.valid || !(backup.flags & kFlOnGround) || (backup.flags & kFlDucking) ||
        !(ctx.local.flags(*ctx.netvars) & kFlOnGround)) {
        return;
    }
    if (engine::EnginePrediction::weapon_type(ctx.weapon_info) == kWeaponTypeGrenade) {
        return;
    }

    const float wpn_max_speed = engine::EnginePrediction::weapon_max_speed(
        ctx.weapon_info, ctx.active_weapon.weapon_mode(*ctx.netvars));
    if (speed_2d < (wpn_max_speed - kMicroSlowdownCapOffset)) {
        return;
    }
    if ((cmd->command_number % 8) != 0) {
        return;
    }

    const float cap_step = cfg.slow_walk ? kMicroSlowdownStepSlow : kMicroSlowdownStepFree;
    adjust_velocity_to_speed(speed_2d - cap_step, true, ctx, cmd);
}

// Reconstructed from 0x4048bb00: simulates up to 16 ticks of ground friction + counter-strafe
// braking and returns predicted stopping offset (`out_stop_origin`).
std::int32_t simulate_stop_ticks(core::Vec3 vel, float min_speed_threshold,
                                 const core::Vec3& start_origin, core::Vec3& out_stop_origin,
                                 const MovementContext& ctx, const sdk::UserCmd* cmd) noexcept {
    out_stop_origin = start_origin;
    const auto* gv = ctx.prediction ? ctx.prediction->globals() : nullptr;
    if (!gv || !ctx.cvars || !ctx.netvars || !cmd) {
        return 0;
    }

    const float dt = gv->interval_per_tick;
    const float sv_stopspeed = ctx.cvars->sv_stopspeed();
    const float sv_friction = ctx.cvars->sv_friction();
    const float sv_accel = ctx.cvars->sv_accelerate();
    const bool accel_use_wpn = ctx.cvars->sv_accelerate_use_weapon_speed();
    const float surface_friction = ctx.local.surface_friction();
    const bool duck_or_slow = (cmd->buttons & kInDuck) != 0 ||
                              (ctx.local.flags(*ctx.netvars) & kFlDucking) != 0;
    const bool is_walking = (cmd->buttons & kInSpeed) != 0 && !duck_or_slow;

    std::int32_t ticks = 0;
    for (std::int32_t i = 0; i < kAutopeekMaxStopTicks; ++i) {
        const float spd = length_3d(vel);
        if (spd <= min_speed_threshold) {
            break;
        }
        ++ticks;

        const float control = (spd < sv_stopspeed) ? sv_stopspeed : spd;
        const float drop = sv_friction * surface_friction * control * dt;
        const float new_spd = std::max(0.0f, spd - drop);
        if (new_spd != spd && spd > 0.0f) {
            const float ratio = new_spd / spd;
            vel.x *= ratio;
            vel.y *= ratio;
            vel.z *= ratio;
        }

        core::Vec3 vel_dir = vel;
        const float friction_spd = normalize_3d_inplace(vel_dir);
        core::Vec3 brake_dir{-vel_dir.x, -vel_dir.y, -vel_dir.z};
        const float cur_proj = vel.x * brake_dir.x + vel.y * brake_dir.y + vel.z * brake_dir.z;
        const float add_speed = 250.0f - cur_proj;
        if (add_speed > 0.0f) {
            float wish_spd_scale = 250.0f;
            if (accel_use_wpn && ctx.weapon_info) {
                wish_spd_scale = engine::EnginePrediction::weapon_max_speed(
                    ctx.weapon_info, ctx.active_weapon.weapon_mode(*ctx.netvars));
            }
            if (duck_or_slow) {
                wish_spd_scale *= 0.34f;
            }
            float accel = sv_accel;
            if (is_walking) {
                const float walk_spd = wish_spd_scale * 0.52f;
                if (std::max(cur_proj, 0.0f) > (walk_spd - 5.0f)) {
                    const float denom = std::max(walk_spd - (walk_spd - 5.0f), kNormEps);
                    const float frac =
                        1.0f - std::clamp((std::max(cur_proj, 0.0f) - (walk_spd - 5.0f)) / denom,
                                          0.0f, 1.0f);
                    accel *= frac;
                }
            }
            const float accel_speed =
                std::min(add_speed, accel * dt * wish_spd_scale * surface_friction);
            vel.x += brake_dir.x * accel_speed;
            vel.y += brake_dir.y * accel_speed;
            vel.z += brake_dir.z * accel_speed;
        }

        out_stop_origin.x += vel.x * dt;
        out_stop_origin.y += vel.y * dt;
        out_stop_origin.z += vel.z * dt;
        (void)friction_spd;
    }

    return ticks;
}

// Reconstructed from 0x401ceaf0: returns furthest directly-visible point along the
// breadcrumb trail back toward `start_origin`.
core::Vec3 find_autopeek_retreat_target(const MovementContext& ctx) noexcept {
    if (g_state.ap_breadcrumbs.empty() || !ctx.trace || !ctx.netvars) {
        return g_state.ap_start_origin;
    }

    const core::Vec3 mins = engine::EnginePrediction::player_mins(false);
    const core::Vec3 maxs = engine::EnginePrediction::player_maxs(false);
    const core::Vec3 origin = ctx.local.origin(*ctx.netvars);
    const core::Vec3 cur_pos{origin.x, origin.y, origin.z + kAutopeekTraceZOffset};

    const core::Vec3 direct_start{g_state.ap_start_origin.x, g_state.ap_start_origin.y,
                                  g_state.ap_start_origin.z + kAutopeekTraceZOffset};
    const engine::GameTrace tr_start = ctx.trace->trace_hull(
        cur_pos, direct_start, mins, maxs, engine::kMaskPlayerSolid, ctx.local.raw());
    if (tr_start.fraction >= 1.0f) {
        return g_state.ap_start_origin;
    }

    for (const core::Vec3& crumb : g_state.ap_breadcrumbs) {
        const core::Vec3 crumb_pos{crumb.x, crumb.y, crumb.z + kAutopeekTraceZOffset};
        const engine::GameTrace tr = ctx.trace->trace_hull(
            cur_pos, crumb_pos, mins, maxs, engine::kMaskPlayerSolid, ctx.local.raw());
        if (tr.fraction >= 1.0f) {
            return crumb;
        }
    }

    return g_state.ap_breadcrumbs.back();
}

} // namespace

void reset_state() noexcept {
    g_state = MovementState{};
}

void clamp_angles_and_move(sdk::UserCmd* cmd) noexcept {
    if (!cmd) {
        return;
    }
    constexpr float kMaxRollAngle = 50.0f;
    cmd->view_angles.x = std::clamp(normalize_angle(cmd->view_angles.x), -89.0f, 89.0f);
    cmd->view_angles.y = normalize_angle(cmd->view_angles.y);
    cmd->view_angles.z = std::clamp(normalize_angle(cmd->view_angles.z), -kMaxRollAngle, kMaxRollAngle);
    cmd->forward_move = std::clamp(cmd->forward_move, -kMaxMove, kMaxMove);
    cmd->side_move = std::clamp(cmd->side_move, -kMaxMove, kMaxMove);
    cmd->up_move = std::clamp(cmd->up_move, -kMaxUpMove, kMaxUpMove);
}

void fix_movement(const core::Vec3& current_angles, const core::Vec3& wish_angles,
                  sdk::UserCmd* cmd) noexcept {
    MovementContext empty_ctx{};
    fix_movement(current_angles, wish_angles, cmd, empty_ctx, false);
}

void fix_movement(const core::Vec3& current_angles, const core::Vec3& wish_angles,
                  sdk::UserCmd* cmd, const MovementContext& ctx,
                  bool ladder_move_override) noexcept {
    if (!cmd) {
        return;
    }

    core::Vec3 wish_fwd{};
    core::Vec3 wish_right{};
    angle_vectors(wish_angles, &wish_fwd, &wish_right, nullptr);

    core::Vec3 cur_fwd{};
    core::Vec3 cur_right{};
    angle_vectors(current_angles, &cur_fwd, &cur_right, nullptr);

    const float inv_wf = 1.0f / (length_2d(wish_fwd) + kNormEps);
    const float inv_wr = 1.0f / (length_2d(wish_right) + kNormEps);
    const float inv_cf = 1.0f / (length_2d(cur_fwd) + kNormEps);
    const float inv_cr = 1.0f / (length_2d(cur_right) + kNormEps);

    const float wf_x = wish_fwd.x * inv_wf;
    const float wf_y = wish_fwd.y * inv_wf;
    const float wr_x = wish_right.x * inv_wr;
    const float wr_y = wish_right.y * inv_wr;

    const float cf_x = cur_fwd.x * inv_cf;
    const float cf_y = cur_fwd.y * inv_cf;
    const float cr_x = cur_right.x * inv_cr;
    const float cr_y = cur_right.y * inv_cr;

    const float wish_vel_x = wf_x * cmd->forward_move + wr_x * cmd->side_move;
    const float wish_vel_y = wf_y * cmd->forward_move + wr_y * cmd->side_move;

    const float det = cr_y * cf_x - cr_x * cf_y;
    if (std::fabs(det) > 1e-6f) {
        const float new_fwd = (wish_vel_x * cr_y - wish_vel_y * cr_x) / det;
        const float new_side = (wish_vel_y * cf_x - wish_vel_x * cf_y) / det;
        cmd->forward_move = new_fwd;
        cmd->side_move = new_side;
    }

    const float mag = std::sqrt(cmd->forward_move * cmd->forward_move +
                                cmd->side_move * cmd->side_move);
    if (mag > 0.0f) {
        const float clamped_mag = std::clamp(mag, -kMaxMove, kMaxMove);
        const float scale = clamped_mag / (mag + kNormEps);
        cmd->forward_move *= scale;
        cmd->side_move *= scale;
    }

    const bool on_ladder =
        ladder_move_override && ctx.local.valid() && ctx.local.move_type() == kMoveTypeLadder;
    if (on_ladder && cmd->view_angles.x >= 45.0f && ctx.engine_view_angles.x < 45.0f) {
        cmd->forward_move = -cmd->forward_move;
    }

    cmd->forward_move = std::clamp(cmd->forward_move, -kMaxMove, kMaxMove);
    cmd->side_move = std::clamp(cmd->side_move, -kMaxMove, kMaxMove);
    cmd->up_move = std::clamp(cmd->up_move, -kMaxUpMove, kMaxUpMove);

    if (on_ladder) {
        cmd->buttons &= ~kMoveKeyMask;
        if (cmd->forward_move > 200.0f) {
            cmd->buttons |= kInForward;
        } else if (cmd->forward_move < -200.0f) {
            cmd->buttons |= kInBack;
        }
        if (cmd->side_move > 200.0f) {
            cmd->buttons |= kInMoveRight;
        } else if (cmd->side_move < -200.0f) {
            cmd->buttons |= kInMoveLeft;
        }
    } else if (std::fabs(normalize_angle(current_angles.y - wish_angles.y)) > 0.01f) {
        // Skeet command_transform.cpp:44-76,148: keep direction buttons synchronized
        // with reoriented forward_move / side_move.
        cmd->buttons &= ~kMoveKeyMask;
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

void process_pre_prediction(const MovementContext& ctx, const MovementConfig& cfg,
                            sdk::UserCmd* cmd, core::Vec3& in_out_wish_angles) noexcept {
    if (!ctx.local.valid() || !ctx.netvars || !cmd) {
        return;
    }

    // Infinite Duck Stamina (0x401ad124)
    if (cfg.infinite_duck_stamina) {
        cmd->buttons |= kInBullrush;
    }

    // Do not attack while jumping / special movement if restricted (reserved, only run on walk/air)
    const std::uint8_t move_type = ctx.local.move_type();
    if (move_type == kMoveTypeNoClip || move_type == kMoveTypeLadder ||
        move_type == kMoveTypeObserver) {
        return;
    }

    const std::int32_t pre_flags = ctx.local.flags(*ctx.netvars);

    // Bunnyhop (0x401ad213..0x401ad37c)
    if (cfg.bunnyhop && ctx.local.water_level() < 2 && !(pre_flags & kFlFrozen)) {
        if (g_state.need_release_jump) {
            if (cmd->buttons & kInJump) {
                g_state.need_release_jump = false;
            }
        } else {
            if (pre_flags & kFlOnGround) {
                g_state.rolled_for_air = false;
            } else {
                bool should_clear_jump = false;
                if (!g_state.rolled_for_air) {
                    if (cfg.enforce_hop_limits &&
                        static_cast<float>(g_state.hops_count) >= static_cast<float>(cfg.min_hops)) {
                        if (static_cast<float>(g_state.hops_count) >=
                            static_cast<float>(cfg.max_hops)) {
                            g_state.roll_result = false;
                            g_state.rolled_for_air = true;
                        } else {
                            const std::int32_t roll = random_int(0, 100);
                            g_state.rolled_for_air = true;
                            g_state.roll_result = (static_cast<float>(roll) <= cfg.hop_chance);
                            if (g_state.roll_result) {
                                ++g_state.hops_count;
                            }
                            should_clear_jump = g_state.roll_result;
                        }
                    } else {
                        ++g_state.hops_count;
                        g_state.rolled_for_air = true;
                        g_state.roll_result = true;
                        should_clear_jump = true;
                    }
                } else {
                    should_clear_jump = g_state.roll_result;
                }

                if (should_clear_jump) {
                    cmd->buttons &= ~kInJump;
                }
            }
        }
    } else {
        g_state.hops_count = 0;
        g_state.rolled_for_air = false;
    }

    // Autostrafer (0x401adfb0)
    autostrafe_run(ctx, cfg, cmd, in_out_wish_angles);

    // Jump Bug (0x401ad381)
    if (cfg.jump_bug && !(pre_flags & kFlOnGround) && ctx.prediction && ctx.prediction->valid()) {
        cmd->buttons |= kInDuck;
        ctx.prediction->run_prediction(ctx.local, *ctx.netvars, cmd, true);
        if (ctx.local.flags(*ctx.netvars) & kFlOnGround) {
            cmd->buttons &= ~kInDuck;
        }
        ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
    }

    // Fast Stop (0x401ad3e1..0x401ad569) — counter-strafe only above 15 u/s so
    // ground friction finishes the stop cleanly without overshooting/drifting at rest.
    if (cfg.fast_stop && (ctx.local.flags(*ctx.netvars) & kFlOnGround) &&
        !(cmd->buttons & (kMoveKeyMask | kInJump)) &&
        std::fabs(cmd->forward_move) < 1.0f && std::fabs(cmd->side_move) < 1.0f) {
        const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
        const float speed_2d = length_2d(vel);
        if (speed_2d >= 15.0f) {
            core::Vec3 vel_angles{};
            vector_angles(vel, vel_angles);
            const float delta_yaw = (cmd->view_angles.y - vel_angles.y) * kDegToRad;
            cmd->forward_move = std::cos(delta_yaw) * -kMaxMove;
            cmd->side_move = std::sin(delta_yaw) * -kMaxMove;
        }
    }
}

void process_post_prediction(const MovementContext& ctx, const MovementConfig& cfg,
                             sdk::UserCmd* cmd) noexcept {
    if (!ctx.local.valid() || !ctx.netvars || !cmd || !ctx.prediction || !ctx.prediction->valid()) {
        return;
    }

    const std::uint8_t move_type = ctx.local.move_type();
    if (move_type == kMoveTypeNoClip || move_type == kMoveTypeLadder ||
        move_type == kMoveTypeObserver) {
        return;
    }

    const auto& backup = ctx.prediction->pre_backup();
    if (!backup.valid) {
        return;
    }

    // Slow Walk (0x401acebd..0x401acf44)
    if (cfg.slow_walk && (backup.buttons & kMoveKeyMask)) {
        cmd->buttons &= ~kInSpeed;
        const float speed_pct = std::clamp(cfg.slow_walk_speed_pct, 0.0f, 100.0f) * 0.01f;
        const float wpn_max = ctx.local.get_player_max_speed();
        const float target_speed = wpn_max * kSlowWalkSpeedMultiplier * speed_pct;
        adjust_velocity_to_speed(target_speed, true, ctx, cmd);
    }

    // Edge Jump (0x401acf44..0x401acf85)
    if (cfg.edge_jump) {
        if ((backup.flags & kFlOnGround) && !(ctx.local.flags(*ctx.netvars) & kFlOnGround)) {
            cmd->buttons |= kInJump;
            ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
        }
    }

    // Edge Bug Helper (0x401acf85..0x401acfec / 0x401ad02d)
    if (cfg.edge_bug_helper && !(cfg.fake_ducking && (cmd->command_number & 1))) {
        if (backup.flags & kFlOnGround) {
            bool left_ground = false;
            for (std::int32_t t = 0; t < kEdgeBugLookaheadTicks; ++t) {
                if (!(ctx.local.flags(*ctx.netvars) & kFlOnGround)) {
                    adjust_velocity_to_speed(0.0f, true, ctx, cmd);
                    left_ground = true;
                    break;
                }
                ctx.prediction->run_prediction(ctx.local, *ctx.netvars, cmd, true);
            }
            if (!left_ground) {
                ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
            }
        } else {
            ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
        }
    }

    // Sneak (0x401acfec..0x401ad028)
    if (cfg.sneak) {
        if (!(backup.flags & kFlOnGround) && (ctx.local.flags(*ctx.netvars) & kFlOnGround)) {
            cmd->buttons |= kInDuck;
        }
    }

    // Micro speed-cap (0x401ad570)
    process_micro_slowdown(ctx, cfg, cmd);
}

void notify_autopeek_shot() noexcept {
    g_state.ap_shot_triggered = true;
    if (g_state.ap_key_latched) {
        g_state.ap_should_retreat = true;
        g_state.ap_wait_release = true;
    }
}

void on_autopeek_spawn() noexcept {
    g_state.ap_reset_origin = true;
}

void reset_autopeek_origin_flag() noexcept {
    g_state.ap_shot_triggered = false;
    g_state.ap_reset_origin = false;
    g_state.ap_should_retreat = false;
    g_state.ap_wait_release = false;
    g_state.ap_breadcrumbs.clear();
}

void process_autopeek(const MovementContext& ctx, const MovementConfig& cfg,
                      sdk::UserCmd* cmd, core::Vec3& in_out_wish_angles) noexcept {
    if (!ctx.local.valid() || !ctx.netvars || !cmd || !ctx.prediction || !ctx.prediction->valid() ||
        !ctx.trace || !ctx.trace->valid()) {
        g_state.ap_active = false;
        g_state.ap_breadcrumbs.clear();
        return;
    }

    if (!cfg.autopeek) {
        g_state.ap_key_latched = false;
        g_state.ap_active = false;
        g_state.ap_should_retreat = false;
        g_state.ap_wait_release = false;
        g_state.ap_shot_triggered = false;
        g_state.ap_reset_origin = false;
        g_state.ap_breadcrumbs.clear();
        return;
    }

    const core::Vec3 origin = ctx.local.origin(*ctx.netvars);
    const auto* gv = ctx.prediction->globals();

    if (!g_state.ap_key_latched) {
        g_state.ap_key_latched = true;
        g_state.ap_should_retreat = false;
        g_state.ap_wait_release = false;
        g_state.ap_shot_triggered = false;
        g_state.ap_reset_origin = false;
        g_state.ap_start_origin = origin;
        g_state.ap_last_clear_pos = origin;
        g_state.ap_breadcrumbs.clear();
    } else if (g_state.ap_reset_origin) {
        g_state.ap_should_retreat = false;
        g_state.ap_wait_release = false;
        g_state.ap_start_origin = origin;
        g_state.ap_last_clear_pos = origin;
        g_state.ap_breadcrumbs.clear();
        g_state.ap_reset_origin = false;
    }

    if (g_state.ap_shot_triggered) {
        g_state.ap_should_retreat = true;
        g_state.ap_wait_release = true;
        if (gv) {
            g_state.ap_shot_tick = gv->tick_count;
        }
        g_state.ap_shot_triggered = false;
    }

    // Trigger retreat on actual shot (Mode 1 = Retreat On Shot; also active in Retreat Always)
    if (cmd->buttons & kInAttack) {
        bool can_fire = true;
        if (gv && ctx.active_weapon.valid()) {
            const float cur_time =
                static_cast<float>(ctx.local.tick_base(*ctx.netvars)) * gv->interval_per_tick;
            const float next_atk = ctx.active_weapon.next_primary_attack(*ctx.netvars);
            const std::int32_t wtype = engine::EnginePrediction::weapon_type(ctx.weapon_info);
            if (wtype == kWeaponTypeGrenade || cur_time < next_atk) {
                can_fire = false;
            }
        }
        if (can_fire) {
            g_state.ap_should_retreat = true;
            g_state.ap_wait_release = true;
            if (gv) {
                g_state.ap_shot_tick = gv->tick_count;
            }
        }
    }

    g_state.ap_active = true;

    const auto& backup = ctx.prediction->pre_backup();
    const std::int32_t move_buttons = (backup.valid ? backup.buttons : cmd->buttons) & kMoveKeyMask;

    // Record breadcrumb when LOS to previous breadcrumb breaks
    const core::Vec3 prev_anchor =
        g_state.ap_breadcrumbs.empty() ? g_state.ap_start_origin : g_state.ap_breadcrumbs.back();
    const core::Vec3 mins = engine::EnginePrediction::player_mins(false);
    const core::Vec3 maxs = engine::EnginePrediction::player_maxs(false);
    const core::Vec3 trace_cur{origin.x, origin.y, origin.z + kAutopeekTraceZOffset};
    const core::Vec3 trace_prev{prev_anchor.x, prev_anchor.y,
                                prev_anchor.z + kAutopeekTraceZOffset};
    const engine::GameTrace trail_tr = ctx.trace->trace_hull(
        trace_cur, trace_prev, mins, maxs, engine::kMaskPlayerSolid, ctx.local.raw());
    if (trail_tr.fraction >= 1.0f) {
        g_state.ap_last_clear_pos = origin;
    } else {
        g_state.ap_breadcrumbs.push_back(g_state.ap_last_clear_pos);
    }

    // Decide whether we should retreat this tick (0x401ce6c9..0x401ce918)
    bool do_retreat = false;
    if (cfg.autopeek_mode == 0) {
        // Retreat Always: retreat whenever movement keys are NOT held (or after shot if released)
        if (move_buttons == 0) {
            do_retreat = true;
        } else {
            g_state.ap_should_retreat = false;
        }
    } else if (cfg.autopeek_mode == 1) {
        // Retreat On Shot
        if (g_state.ap_should_retreat) {
            if (g_state.ap_wait_release) {
                if (move_buttons == 0) {
                    g_state.ap_wait_release = false;
                }
                do_retreat = true;
            } else if (move_buttons == 0) {
                do_retreat = true;
            } else {
                g_state.ap_should_retreat = false;
            }
        }
    }

    if (!do_retreat) {
        return;
    }

    bool removed_jump = false;
    if (cmd->buttons & kInJump) {
        cmd->buttons &= ~kInJump;
        removed_jump = true;
    }

    const core::Vec3 target = find_autopeek_retreat_target(ctx);
    const float yaw_to_target = std::atan2(target.y - origin.y, target.x - origin.x) * kRadToDeg;
    const float move_yaw = normalize_angle(cmd->view_angles.y - yaw_to_target);
    const float move_rad = move_yaw * kDegToRad;
    const float wish_fwd = std::cos(move_rad) * kMaxMove;
    const float wish_side = std::sin(move_rad) * kMaxMove;

    const core::Vec3 vel = backup.valid ? backup.velocity : ctx.local.velocity(*ctx.netvars);
    const core::Vec3 sim_start = backup.valid ? backup.origin : origin;
    core::Vec3 stop_origin{};
    simulate_stop_ticks(vel, 0.0f, sim_start, stop_origin, ctx, cmd);

    const float stop_dist = std::hypot(stop_origin.x - g_state.ap_start_origin.x,
                                       stop_origin.y - g_state.ap_start_origin.y);
    const float cur_dist = std::hypot(g_state.ap_start_origin.x - origin.x,
                                      g_state.ap_start_origin.y - origin.y);
    const float target_dist = std::hypot(g_state.ap_start_origin.x - target.x,
                                         g_state.ap_start_origin.y - target.y);

    if (target_dist <= kAutopeekClearTrailDist && !g_state.ap_breadcrumbs.empty()) {
        g_state.ap_breadcrumbs.clear();
    }

    if (cur_dist <= kAutopeekArrivalDist) {
        g_state.ap_breadcrumbs.clear();
        if (removed_jump) {
            ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
        }
        return;
    }

    if (stop_dist <= kAutopeekStopTargetDist && gv && gv->tick_count > (g_state.ap_shot_tick + 2)) {
        const core::Vec3 cur_vel = ctx.local.velocity(*ctx.netvars);
        core::Vec3 vel_angles{};
        vector_angles(cur_vel, vel_angles);
        const float delta_yaw = (cmd->view_angles.y - vel_angles.y) * kDegToRad;
        cmd->forward_move = std::cos(delta_yaw) * -kMaxMove;
        cmd->side_move = std::sin(delta_yaw) * -kMaxMove;
        in_out_wish_angles = cmd->view_angles;
        g_state.ap_should_retreat = false;
        g_state.ap_wait_release = false;
        ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
        return;
    }

    cmd->forward_move = wish_fwd;
    cmd->side_move = wish_side;
    cmd->up_move = 0.0f;
    in_out_wish_angles = cmd->view_angles;
    ctx.prediction->repredict(ctx.local, *ctx.netvars, cmd);
}

void process_ladder(const MovementContext& ctx, const MovementConfig& cfg,
                    sdk::UserCmd* cmd) noexcept {
    if (!ctx.local.valid() || !ctx.netvars || !cmd) {
        return;
    }
    if (ctx.local.move_type() != kMoveTypeLadder) {
        return;
    }
    if (!cfg.ladder_antiaim && !cfg.fast_ladder_move) {
        return;
    }

    const core::Vec3 ladder_normal = ctx.local.ladder_normal(*ctx.netvars);
    const core::Vec3 vel = ctx.local.velocity(*ctx.netvars);
    if (length_3d(vel) == 0.0f && !cfg.fast_ladder_move) {
        return;
    }

    if (cfg.ladder_antiaim) {
        if (!(ctx.local.flags(*ctx.netvars) & kFlOnGround)) {
            cmd->view_angles.x = 89.0f;
        }
        if (ladder_normal.x != 0.0f || ladder_normal.y != 0.0f || ladder_normal.z != 0.0f) {
            core::Vec3 neg_normal{-ladder_normal.x, -ladder_normal.y, -ladder_normal.z};
            core::Vec3 ladder_ang{};
            vector_angles(neg_normal, ladder_ang);
            cmd->view_angles.y = ladder_ang.y;
        }
    }

    if (cfg.fast_ladder_move && cmd->forward_move != 0.0f) {
        if (cmd->forward_move > 0.0f) {
            cmd->view_angles.y += 50.0f;
        } else {
            cmd->view_angles.y += 65.0f;
        }
    }
}

AutopeekRenderState get_autopeek_render_state() noexcept {
    return AutopeekRenderState{
        g_state.ap_active,
        g_state.ap_should_retreat,
        g_state.ap_start_origin,
        g_state.ap_breadcrumbs,
    };
}

} // namespace primordial::movement
