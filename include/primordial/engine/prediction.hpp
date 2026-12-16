#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/sdk_types.hpp"

#include <array>
#include <cstdint>

namespace primordial::engine {

// Verified against CS:GO 1.38.8.1 client.dll sub_10438090 / sub_104383B0:
// +0xC8 = weapon_type (int), +0xDC = cycle_time (float),
// +0x134 = max_speed (float), +0x138 = max_speed_alt (float).
struct WeaponInfo {
    [[nodiscard]] std::int32_t weapon_type(const void* raw) const noexcept;
    [[nodiscard]] float max_speed(const void* raw, std::int32_t weapon_mode) const noexcept;
};

struct MoveData {
    std::array<std::uint8_t, 512> raw{};
};

struct PredictionBackup {
    std::int32_t flags{0};
    std::uint8_t move_type{0};
    core::Vec3 origin{};
    core::Vec3 velocity{};
    core::Vec3 view_offset{};
    core::Vec3 view_angles{};
    float forward_move{0.0f};
    float side_move{0.0f};
    float up_move{0.0f};
    std::int32_t buttons{0};
    float duck_amount{0.0f};
    float duck_speed{0.0f};
    float surface_friction{1.0f};
    std::int32_t tick_base{0};
    float cur_time{0.0f};
    float frame_time{0.0f};
    bool in_prediction{false};
    bool is_first_time_predicted{false};
    bool valid{false};
};

class EnginePrediction {
public:
    bool initialize() noexcept;

    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] sdk::GlobalVarsBase* globals() const noexcept;
    [[nodiscard]] const void* get_weapon_info(std::int16_t item_def_index) const noexcept;
    [[nodiscard]] static std::int32_t weapon_type(const void* weapon_info) noexcept;
    [[nodiscard]] static float weapon_cycle_time(const void* weapon_info) noexcept;
    [[nodiscard]] static float weapon_max_speed(const void* weapon_info,
                                                std::int32_t weapon_mode) noexcept;
    [[nodiscard]] static core::Vec3 player_mins(bool ducked) noexcept;
    [[nodiscard]] static core::Vec3 player_maxs(bool ducked) noexcept;

    void save_backup(sdk::PlayerEntity local, const NetvarManager& netvars,
                     const sdk::UserCmd* cmd) noexcept;
    void begin_frame(sdk::PlayerEntity local, const NetvarManager& netvars,
                     sdk::UserCmd* cmd) noexcept;
    void run_prediction(sdk::PlayerEntity local, const NetvarManager& netvars,
                        sdk::UserCmd* cmd, bool step_tick = false) noexcept;
    void repredict(sdk::PlayerEntity local, const NetvarManager& netvars,
                   sdk::UserCmd* cmd) noexcept;
    void end_frame(sdk::PlayerEntity local, const NetvarManager& netvars) noexcept;

    [[nodiscard]] const PredictionBackup& pre_backup() const noexcept { return backup_; }

private:
    void restore_entity_state(sdk::PlayerEntity local) const noexcept;

    using Md5PseudoRandomFn = std::uint32_t(__cdecl*)(std::uint32_t);
    using RestoreEntityToPredictedFrameFn = void(__stdcall*)(std::int32_t, std::int32_t);

    void* prediction_{nullptr};
    void* game_movement_{nullptr};
    void** move_helper_ptr_{nullptr};
    void* weapon_system_{nullptr};
    sdk::GlobalVarsBase** globals_ptr_{nullptr};
    std::int32_t* prediction_random_seed_{nullptr};
    void** prediction_player_{nullptr};
    std::int32_t current_cmd_offset_{0x3348};
    Md5PseudoRandomFn md5_pseudo_random_{nullptr};
    RestoreEntityToPredictedFrameFn restore_predicted_frame_{nullptr};

    MoveData move_data_{};
    PredictionBackup backup_{};
    float saved_cur_time_{0.0f};
    float saved_frame_time_{0.0f};
    bool saved_in_prediction_{false};
    bool saved_first_time_predicted_{false};
    bool frame_active_{false};
    bool prediction_ran_{false};
};

} // namespace primordial::engine
