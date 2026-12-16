#pragma once

#include "primordial/core/types.hpp"

#include <cstdint>

namespace primordial::sdk {

struct UserCmd {
    void* vtable{};
    std::int32_t command_number{};
    std::int32_t tick_count{};
    core::Vec3 view_angles{};
    core::Vec3 aim_direction{};
    float forward_move{};
    float side_move{};
    float up_move{};
    std::int32_t buttons{};
    std::uint8_t impulse{};
    std::int32_t weapon_select{};
    std::int32_t weapon_subtype{};
    std::int32_t random_seed{};
    std::int16_t mouse_dx{};
    std::int16_t mouse_dy{};
    bool has_been_predicted{};
    std::uint8_t pad_0x41[0x18]{};
};
static_assert(sizeof(UserCmd) == 0x64, "CS:GO UserCmd must be 0x64 bytes");

struct VerifiedUserCmd {
    UserCmd cmd{};
    std::uint32_t crc{};
};
static_assert(sizeof(VerifiedUserCmd) == 0x68, "CS:GO VerifiedUserCmd must be 0x68 bytes");

struct GlobalVarsBase {
    float real_time{};
    std::int32_t frame_count{};
    float absolute_frame_time{};
    float absolute_frame_start_time_stddev{};
    float cur_time{};
    float frame_time{};
    std::int32_t max_clients{};
    std::int32_t tick_count{};
    float interval_per_tick{};
    float interpolation_amount{};
    std::int32_t sim_ticks_this_frame{};
    std::int32_t network_protocol{};
    void* save_data{};
    bool client{};
    bool remote_client{};
};

} // namespace primordial::sdk
