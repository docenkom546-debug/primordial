#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/cvar.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"

#include <cstdint>

namespace features::rage::aimbot {

struct lua_hit_t {
    std::int32_t target_index{};
    std::int32_t damage{};
    std::int32_t hitgroup{};
    ::primordial::core::Vec3 aim_point{};
};

struct lua_miss_t {
    std::int32_t target_index{};
    std::int32_t hitchance{};
    std::int32_t hitgroup{};
    ::primordial::core::Vec3 aim_point{};
};

struct lua_shot_t {
    std::int32_t target_index{};
    std::int32_t damage{};
    std::int32_t hitchance{};
    std::int32_t hitgroup{};
    bool safe_point{};
};

} // namespace features::rage::aimbot

namespace features::rage::target_selection {

struct lua_context_t {
    std::int32_t target_index{};
    float fov{};
    float distance{};
    std::int32_t health{};
};

} // namespace features::rage::target_selection

namespace primordial::rage::aimbot {

struct AimbotContext {
    const engine::EngineClient* eng{nullptr};
    sdk::PlayerEntity local{nullptr};
    sdk::WeaponEntity active_weapon{nullptr};
    const void* weapon_info{nullptr};
    const engine::NetvarManager* netvars{nullptr};
    const engine::CvarManager* cvars{nullptr};
    engine::EnginePrediction* prediction{nullptr};
    core::Vec3 camera_angles{};
    bool can_fire{false};
};

void reset_state() noexcept;

// Runs Ragebot target selection, autostop, autoscope, hitscan, and firing (0x401C3DC0).
// Returns true if cmd->view_angles was modified with silent/aimbot angles.
bool process_create_move(const AimbotContext& ctx, sdk::UserCmd* cmd,
                         bool& out_should_autostop, bool& out_stop_crouch) noexcept;

// Returns true if Ragebot fired a shot on this tick.
[[nodiscard]] bool did_fire_shot() noexcept;

// Returns active ragebot weapon config prefix ("auto", "scout", "awp", "deagle", "r8", "rpistol", "rother", "zeus").
[[nodiscard]] const char* weapon_config_prefix(std::int16_t item_def_index) noexcept;

} // namespace primordial::rage::aimbot
