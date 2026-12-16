#pragma once

#include "primordial/render/draw_list.hpp"
#include "primordial/ui/input.hpp"
#include "primordial/ui/menu_window.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace primordial::ui {

MenuWindow& get_menu_window() noexcept;
InputState& get_input_state() noexcept;
void ensure_menu_initialized(std::int32_t screen_w, std::int32_t screen_h) noexcept;
void set_spectators(std::vector<std::string> names) noexcept;
void render_menu(render::DrawListWrapper& dl, float delta_time, float wheel_delta) noexcept;

enum class InfoLogChannel : std::size_t {
    screen = 0,
    console = 1
};

enum class InfoLogType : std::size_t {
    damage = 0,
    hurt = 1,
    purchase = 2,
    aimbot = 3
};

struct InfoLogSegment {
    std::string text;
    bool accent{false};
};

[[nodiscard]] bool info_log_enabled(InfoLogChannel channel, InfoLogType type) noexcept;
void push_info_log(std::vector<InfoLogSegment> segments,
                   bool to_screen, bool to_console,
                   bool truncate_128 = false) noexcept;
void clear_info_logs() noexcept;

struct ModelChamsProfile {
    bool enabled{false};
    std::size_t style{0};
    render::Color4u8 color{255, 255, 255, 255};
    bool xqz{false};
    render::Color4u8 xqz_color{255, 255, 255, 255};
    float reflectivity{0.0f};
    render::Color4u8 refl_color{255, 255, 255, 255};
    float pearlescence{0.0f};
    float shine{0.0f};
    render::Color4u8 shine_color{255, 255, 255, 255};
    float rim{0.0f};
    bool glow_overlay{false};
    render::Color4u8 glow_ov_color{255, 255, 255, 255};
};

struct ModelGlowProfile {
    bool enabled{false};
    std::size_t style{0};
    render::Color4u8 color{255, 255, 255, 255};
};

[[nodiscard]] bool cfg_bool(std::string_view key, bool fallback = false) noexcept;
[[nodiscard]] float cfg_float(std::string_view key, float fallback = 0.0f) noexcept;
[[nodiscard]] std::size_t cfg_index(std::string_view key, std::size_t fallback = 0) noexcept;
[[nodiscard]] bool cfg_multi(std::string_view key, std::size_t item_idx) noexcept;
[[nodiscard]] bool cfg_key_active(std::string_view key) noexcept;
[[nodiscard]] bool cfg_key_is_always_on(std::string_view key) noexcept;
[[nodiscard]] render::Color4u8 cfg_color(std::string_view key) noexcept;
[[nodiscard]] ModelChamsProfile get_model_chams_profile(std::size_t team_idx,
                                                        std::size_t type_idx) noexcept;
[[nodiscard]] ModelGlowProfile get_model_glow_profile(std::size_t team_idx) noexcept;
void poll_all_keybinds() noexcept;

} // namespace primordial::ui
