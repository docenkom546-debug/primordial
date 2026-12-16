#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"
#include "primordial/engine/trace.hpp"

#include <cstdint>

namespace primordial::engine {
class EngineClient;
}

namespace features::rage::anti_aim {

struct lua_context_t {
    float pitch{};
    float yaw{};
    float desync_amount{};
    bool send_packet{true};
    bool fakelag_active{false};
};

} // namespace features::rage::anti_aim

namespace primordial::anti_aim {

struct AntiAimContext {
    const engine::EngineClient* eng{nullptr};
    sdk::PlayerEntity local{nullptr};
    sdk::WeaponEntity active_weapon{nullptr};
    const void* weapon_info{nullptr};
    const engine::NetvarManager* netvars{nullptr};
    const engine::EngineTrace* trace{nullptr};
    engine::EnginePrediction* prediction{nullptr};
    core::Vec3 camera_angles{};
    bool can_fire{false};
    bool slow_walking{false};
};

void reset_state() noexcept;
void notify_enemy_shot(std::int32_t shooter_index) noexcept;

// Applies pitch, yaw base, manual, auto-direction, anti-knife, rotate, jitter, body lean, and leg slide.
// Returns true if cmd->view_angles was modified (caller should return false from CreateMove).
bool process_create_move(const AntiAimContext& ctx, sdk::UserCmd* cmd) noexcept;

// Applies desync choked angle + LBY micromovement after fakelag settles g_send_packet.
// Returns true if cmd was modified on this tick (caller should re-run clamp + movement_fix).
bool apply_desync_post(const AntiAimContext& ctx, sdk::UserCmd* cmd, bool send_packet,
                       core::Vec3& out_real_angles, core::Vec3& out_fake_angles) noexcept;

// Applies leg movement slide button overrides; must run after the final movement fixup.
void apply_leg_slide(sdk::UserCmd* cmd, bool in_air = false) noexcept;

// Updates packet-rate jitter step and thirdperson preview angle after fakelag settles g_send_packet.
void on_post_create_move(const core::Vec3& final_angles, bool send_packet,
                         bool aa_applied) noexcept;

// Returns the latest sent Anti-Aim angle for thirdperson local-model preview.
[[nodiscard]] bool get_thirdperson_angles(core::Vec3& out_angles) noexcept;
[[nodiscard]] bool get_fake_angles(core::Vec3& out_angles) noexcept;
[[nodiscard]] std::int32_t get_desync_side() noexcept;
[[nodiscard]] std::int32_t get_manual_direction() noexcept; // 0=none, 1=left, 2=back, 3=right

} // namespace primordial::anti_aim
