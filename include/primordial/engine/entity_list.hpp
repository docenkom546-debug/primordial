#pragma once

#include "primordial/core/types.hpp"

#include <cstdint>

namespace primordial::engine {

struct PlayerInfo {
    std::uint64_t version{};
    std::uint64_t xuid{};
    char name[128]{};
    std::int32_t user_id{};
    char guid[33]{};
    std::uint32_t friends_id{};
    char friends_name[128]{};
    bool fake_player{};
    bool is_hltv{};
    std::uint32_t custom_files[4]{};
    std::uint8_t files_downloaded{};
};

class EngineClient {
public:
    bool initialize() noexcept;

    [[nodiscard]] std::int32_t get_local_player() const noexcept;
    [[nodiscard]] bool is_in_game() const noexcept;
    [[nodiscard]] bool is_connected() const noexcept;
    [[nodiscard]] void* get_client_entity(std::int32_t index) const noexcept;
    [[nodiscard]] void* get_client_entity_from_handle(std::uint32_t handle) const noexcept;
    [[nodiscard]] bool get_player_info(std::int32_t index, PlayerInfo& out) const noexcept;
    [[nodiscard]] const float* world_to_screen_matrix() const noexcept;
    void get_screen_size(std::int32_t& w, std::int32_t& h) const noexcept;
    void get_view_angles(core::Vec3& out) const noexcept;
    void set_view_angles(const core::Vec3& angles) const noexcept;
    [[nodiscard]] void* get_net_channel_info() const noexcept;
    [[nodiscard]] float get_latency(std::int32_t flow) const noexcept;
    [[nodiscard]] std::int32_t get_max_clients() const noexcept;
    [[nodiscard]] std::int32_t get_highest_entity_index() const noexcept;
    [[nodiscard]] std::int32_t get_player_for_user_id(std::int32_t user_id) const noexcept;
    void execute_client_cmd(const char* cmd) const noexcept;

private:
    void* engine_{nullptr};
    void* entity_list_{nullptr};
};

} // namespace primordial::engine
