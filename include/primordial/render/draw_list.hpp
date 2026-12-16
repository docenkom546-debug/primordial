#pragma once

#include "primordial/ui/input.hpp"

#include <cstdint>
#include <string_view>

struct ImDrawList;
struct ImFont;

namespace primordial::render {

struct Color4u8 {
    std::uint8_t r{255};
    std::uint8_t g{255};
    std::uint8_t b{255};
    std::uint8_t a{255};

    constexpr Color4u8() = default;
    constexpr Color4u8(std::uint8_t r_, std::uint8_t g_, std::uint8_t b_,
                       std::uint8_t a_ = 255) noexcept
        : r(r_), g(g_), b(b_), a(a_) {}

    static constexpr Color4u8 from_abgr(std::uint32_t abgr) noexcept {
        return {static_cast<std::uint8_t>(abgr & 0xFFu),
                static_cast<std::uint8_t>((abgr >> 8) & 0xFFu),
                static_cast<std::uint8_t>((abgr >> 16) & 0xFFu),
                static_cast<std::uint8_t>((abgr >> 24) & 0xFFu)};
    }

    [[nodiscard]] constexpr std::uint32_t to_imgui_col32(float alpha_scale = 1.0f) const noexcept {
        const auto scaled_a = static_cast<std::uint32_t>(static_cast<float>(a) * alpha_scale);
        return (scaled_a << 24) | (static_cast<std::uint32_t>(b) << 16) |
               (static_cast<std::uint32_t>(g) << 8) | static_cast<std::uint32_t>(r);
    }
};

enum class TextAlign : std::int32_t {
    left = 0,
    right = 1,
    center_x = 2,
    center_y = 3,
    right_center_y = 4,
    center = 5,
};

enum TextFlags : std::uint32_t {
    text_none = 0,
    text_dropshadow = 0x80u,
    text_outline = 0x200u,
};

// Reconstructed from sub_401F1400.
Color4u8 color_lerp(Color4u8 a, Color4u8 b, float t) noexcept;

// Reconstructed from sub_404755B0..sub_40476150 (Primordial ImDrawList wrappers).
enum class MenuIconId : std::size_t {
    aimbot_tab = 0,
    antiaim_tab,
    visuals_tab,
    misc_tab,
    skins_tab,
    scripts_tab,
    rage_btn,
    legit_btn,
    count
};

enum class WeaponIconId : std::size_t;

class DrawListWrapper {
public:
    void begin(ImDrawList* draw_list, ImFont* ui_font = nullptr, ImFont* icon_font = nullptr,
               float alpha_scale = 1.0f, ImFont* header_font = nullptr,
               void* logo_tex = nullptr, const void* const* icon_textures = nullptr,
               ImFont* bold_font = nullptr, ImFont* small_font = nullptr,
               const void* const* weapon_textures = nullptr,
               ImFont* hud_font = nullptr) noexcept;
    void set_alpha(float alpha_scale) noexcept { alpha_scale_ = alpha_scale; }
    [[nodiscard]] float alpha() const noexcept { return alpha_scale_; }

    void push_clip_rect(ui::Point2i pos, ui::Point2i size, bool intersect = true) const noexcept;
    void pop_clip_rect() const noexcept;

    void add_filled_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                         float rounding = 0.0f, std::int32_t flags = 0) const noexcept;
    void add_filled_rounded_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                 float rounding = 9.0f) const noexcept;
    void add_filled_top_rounded_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                     float rounding = 9.0f) const noexcept;
    void add_filled_bottom_rounded_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                        float rounding = 9.0f) const noexcept;
    void add_outlined_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                           float rounding = 0.0f, std::int32_t flags = 0) const noexcept;
    void add_gradient_rect(ui::Point2i pos, ui::Point2i size, Color4u8 c1, Color4u8 c2,
                           bool horizontal, float rounding = 0.0f) const noexcept;
    void add_circle_filled(ui::Point2i center, float radius, Color4u8 col,
                           int segments = 16) const noexcept;
    void add_circle_filled_gradient(ui::Point2i center, float radius, Color4u8 col_center,
                                    Color4u8 col_edge, int segments = 48) const noexcept;
    void add_circle_outlined(ui::Point2i center, float radius, Color4u8 col,
                             int segments = 32, float thickness = 1.0f) const noexcept;
    void add_triangle_filled(ui::Point2i p1, ui::Point2i p2, ui::Point2i p3,
                             Color4u8 col) const noexcept;
    void add_checkmark(ui::Point2i pos, float size, Color4u8 col) const noexcept;
    void add_reorder_cross(ui::Point2i center, Color4u8 col) const noexcept;
    void add_text(ui::Point2i pos, Color4u8 col, std::string_view text,
                  TextAlign align = TextAlign::left,
                  std::uint32_t flags = text_dropshadow) const noexcept;
    void add_text_bold(ui::Point2i pos, Color4u8 col, std::string_view text,
                       TextAlign align = TextAlign::left,
                       std::uint32_t flags = text_dropshadow) const noexcept;
    void add_text_small(ui::Point2i pos, Color4u8 col, std::string_view text,
                        TextAlign align = TextAlign::left,
                        std::uint32_t flags = text_dropshadow) const noexcept;
    void add_text_hud(ui::Point2i pos, Color4u8 col, std::string_view text,
                      TextAlign align = TextAlign::left,
                      std::uint32_t flags = text_dropshadow) const noexcept;
    void add_icon(ui::Point2i pos, Color4u8 col, std::string_view glyph,
                  TextAlign align = TextAlign::center) const noexcept;
    void add_header_text(ui::Point2i pos, Color4u8 col, std::string_view text,
                         TextAlign align = TextAlign::center) const noexcept;
    void add_search_icon(ui::Point2i center, float radius, Color4u8 col) const noexcept;
    void add_line(ui::Point2i p1, ui::Point2i p2, Color4u8 col,
                  float thickness = 1.0f) const noexcept;
    void add_logo(ui::Point2i pos, ui::Point2i size) const noexcept;
    void add_menu_icon(ui::Point2i pos, Color4u8 col, MenuIconId icon_id) const noexcept;
    [[nodiscard]] ui::Point2i menu_icon_size(MenuIconId icon_id) const noexcept;
    void add_weapon_icon(ui::Point2i pos, Color4u8 col, WeaponIconId icon_id,
                         float target_h = 0.0f) const noexcept;
    [[nodiscard]] ui::Point2i weapon_icon_size(WeaponIconId icon_id,
                                               float target_h = 0.0f) const noexcept;
    [[nodiscard]] ui::Point2i calc_text_size(std::string_view text) const noexcept;
    [[nodiscard]] ui::Point2i calc_text_size_bold(std::string_view text) const noexcept;
    [[nodiscard]] ui::Point2i calc_text_size_small(std::string_view text) const noexcept;
    [[nodiscard]] ui::Point2i calc_text_size_hud(std::string_view text) const noexcept;

private:
    void draw_text_impl(ImFont* font, ui::Point2i pos, Color4u8 col, std::string_view text,
                        TextAlign align, std::uint32_t flags) const noexcept;
    [[nodiscard]] ui::Point2i calc_text_size_impl(ImFont* font,
                                                  std::string_view text) const noexcept;

    ImDrawList* dl_{nullptr};
    ImFont* ui_font_{nullptr};
    ImFont* icon_font_{nullptr};
    ImFont* header_font_{nullptr};
    ImFont* bold_font_{nullptr};
    ImFont* small_font_{nullptr};
    ImFont* hud_font_{nullptr};
    void* logo_tex_{nullptr};
    const void* const* icon_textures_{nullptr};
    const void* const* weapon_textures_{nullptr};
    float alpha_scale_{1.0f};
};

} // namespace primordial::render
