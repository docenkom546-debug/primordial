#pragma once

#include "primordial/engine/cvar.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"
#include "primordial/engine/trace.hpp"

namespace primordial::misc {

struct UtilityContext {
    sdk::PlayerEntity local{nullptr};
    sdk::WeaponEntity active_weapon{nullptr};
    const void* weapon_info{nullptr};
    const engine::EngineClient* eng{nullptr};
    const engine::NetvarManager* netvars{nullptr};
    const engine::CvarManager* cvars{nullptr};
    const engine::EngineTrace* trace{nullptr};
    const engine::EnginePrediction* prediction{nullptr};
};

struct GrenadeLaunchPreview {
    core::Vec3 position{};
    core::Vec3 velocity{};
    core::Vec3 angles{};
    float strength{1.0f};
    float speed{0.0f};
};

[[nodiscard]] bool is_grenade_item(std::int16_t def_idx) noexcept;

void initialize(void** game_rules_ptr = nullptr) noexcept;
void update_frame_cvars(const engine::EngineClient& eng,
                        const engine::CvarManager& cvars) noexcept;
void on_game_event(const char* name, std::int32_t user_id, std::int32_t local_id) noexcept;
void on_pre_prediction(const UtilityContext& ctx, sdk::UserCmd* cmd,
                       core::Vec3& in_out_wish_angles) noexcept;
void process_create_move(const UtilityContext& ctx, sdk::UserCmd* cmd) noexcept;
void on_post_create_move(const UtilityContext& ctx) noexcept;
void shutdown(const engine::EngineClient& eng, const engine::CvarManager& cvars) noexcept;

// Reconstructed from Skeet esp/grenade_prediction_launch.cpp (0x433E76A9 / 0x433BAB00)
// and misc/grenade_command.cpp (super_toss).
void compensate_grenade_movement(const core::Vec3& velocity, float speed,
                                 core::Vec3& in_out_angles) noexcept;
void apply_super_toss_angles(const sdk::PlayerEntity& local, const sdk::WeaponEntity& weapon,
                             const engine::NetvarManager& netvars,
                             const engine::CvarManager& cvars, core::Vec3& in_out_angles,
                             float override_strength = -1.0f,
                             bool subtract_recoil = true) noexcept;
[[nodiscard]] bool compute_visual_grenade_launch(const sdk::PlayerEntity& local,
                                                 const sdk::WeaponEntity& weapon,
                                                 const void* weapon_info,
                                                 const engine::NetvarManager& netvars,
                                                 const engine::CvarManager& cvars,
                                                 const engine::EngineTrace& trace,
                                                 const engine::EnginePrediction& prediction,
                                                 const core::Vec3& engine_view_angles,
                                                 bool super_toss_enabled,
                                                 GrenadeLaunchPreview& out_launch) noexcept;

} // namespace primordial::misc
