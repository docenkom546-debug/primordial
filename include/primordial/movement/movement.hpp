#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/cvar.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"
#include "primordial/engine/trace.hpp"

#include <cstdint>
#include <vector>

namespace primordial::movement {

struct MovementConfig {
    bool bunnyhop{false};
    float hop_chance{100.0f};
    std::int32_t min_hops{0};
    std::int32_t max_hops{16};
    bool enforce_hop_limits{false};

    bool autostrafe{false};
    float strafe_smoothing{50.0f};
    bool easy_strafe{false};

    bool slow_walk{false};
    float slow_walk_speed_pct{50.0f};

    bool fast_stop{false};
    bool infinite_duck_stamina{false};
    bool edge_jump{false};
    bool sneak{false};
    bool edge_bug_helper{false};
    bool jump_bug{false};

    bool autopeek{false};
    std::int32_t autopeek_mode{0}; // 0 = Retreat Always, 1 = Retreat On Shot

    bool ladder_antiaim{false};
    bool fast_ladder_move{false};

    bool rage_micro_slowdown{false};
    bool fake_ducking{false};
};

struct MovementContext {
    sdk::PlayerEntity local{nullptr};
    sdk::WeaponEntity active_weapon{nullptr};
    const void* weapon_info{nullptr};
    const engine::NetvarManager* netvars{nullptr};
    const engine::CvarManager* cvars{nullptr};
    const engine::EngineTrace* trace{nullptr};
    engine::EnginePrediction* prediction{nullptr};
    core::Vec3 engine_view_angles{};
};

struct AutopeekRenderState {
    bool active{false};
    bool retreating{false};
    core::Vec3 start_origin{};
    std::vector<core::Vec3> breadcrumbs{};
};

void reset_state() noexcept;

void clamp_angles_and_move(sdk::UserCmd* cmd) noexcept;

// Reconstructed from 0x401ac590 (movement_fix).
void fix_movement(const core::Vec3& current_angles, const core::Vec3& wish_angles,
                  sdk::UserCmd* cmd) noexcept;

void fix_movement(const core::Vec3& current_angles, const core::Vec3& wish_angles,
                  sdk::UserCmd* cmd, const MovementContext& ctx,
                  bool ladder_move_override) noexcept;

// Reconstructed from 0x401ad040 (movement_process) + 0x401adfb0 (autostrafe_run).
void process_pre_prediction(const MovementContext& ctx, const MovementConfig& cfg,
                            sdk::UserCmd* cmd, core::Vec3& in_out_wish_angles) noexcept;

// Reconstructed from 0x401acde0 (edge features + slow walk) + 0x401ad570 (micro slowdown).
void process_post_prediction(const MovementContext& ctx, const MovementConfig& cfg,
                             sdk::UserCmd* cmd) noexcept;

// Reconstructed from 0x401cede0 + 0x401ce420 + 0x401ceaf0 + 0x4048bb00 (autopeek).
void process_autopeek(const MovementContext& ctx, const MovementConfig& cfg,
                      sdk::UserCmd* cmd, core::Vec3& in_out_wish_angles) noexcept;

// Reconstructed from 0x401cf600 / 0x401cef83 (retreat-on-shot & round/death reset).
void notify_autopeek_shot() noexcept;
void on_autopeek_spawn() noexcept;
void reset_autopeek_origin_flag() noexcept;

// Reconstructed from 0x401cae81..0x401cafeb (Ladder Antiaim & Fast Ladder Move).
void process_ladder(const MovementContext& ctx, const MovementConfig& cfg,
                    sdk::UserCmd* cmd) noexcept;

[[nodiscard]] AutopeekRenderState get_autopeek_render_state() noexcept;

} // namespace primordial::movement
