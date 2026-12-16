#pragma once

#include "primordial/ui/checkbox.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace primordial::ui {

enum class KeybindMode : std::int32_t {
    toggle = 0,
    hold_on = 1,
    hold_off = 2,
    always_on = 3,
    off = 4,
};

// Reconstructed from sub_404454A0 (draw), sub_40445B60 (input),
// sub_40446390 (active evaluation), and sub_40446850 (badge label formatting).
class Keybind : public Element {
public:
    Keybind() = default;
    explicit Keybind(std::string label, std::int32_t default_key = 0,
                     KeybindMode default_mode = KeybindMode::off,
                     bool key_only = false, bool limit_modes = false) noexcept;

    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    [[nodiscard]] std::int32_t key() const noexcept { return key_; }
    [[nodiscard]] std::string_view key_name() const noexcept;
    void set_key(std::int32_t button_code) noexcept;

    [[nodiscard]] KeybindMode mode() const noexcept { return mode_; }
    void set_mode(KeybindMode mode) noexcept;

    [[nodiscard]] bool key_only() const noexcept { return key_only_; }
    [[nodiscard]] bool limit_modes() const noexcept { return limit_modes_; }
    [[nodiscard]] bool is_listening() const noexcept { return listening_; }
    [[nodiscard]] bool is_popup_open() const noexcept { return popup_open_; }
    [[nodiscard]] bool is_active(const InputState& input) const noexcept;
    void poll_toggle(const InputState& input) noexcept;
    [[nodiscard]] bool is_off_mode() const noexcept { return !key_only_ && mode_ == KeybindMode::off; }
    [[nodiscard]] bool is_off_keybind() const noexcept override { return is_off_mode(); }

    [[nodiscard]] Point2i inline_size(const render::DrawListWrapper& dl) const noexcept override;
    void draw_inline(Point2i pos, std::int32_t row_h, const render::DrawListWrapper& dl,
                     const InputState& input, float delta_time) override;
    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 21; }
    void draw_overlay(const render::DrawListWrapper& dl, const InputState& input) override;
    void reset_focus(bool recursive) noexcept override;

private:
    [[nodiscard]] std::string format_badge_text() const;
    [[nodiscard]] std::int32_t compute_badge_width(const render::DrawListWrapper& dl,
                                                   std::int32_t max_w,
                                                   std::int32_t min_w,
                                                   std::string_view badge_text) const noexcept;
    void draw_badge(Point2i badge_pos, std::int32_t badge_w, std::int32_t row_h,
                    std::string_view badge_text, const render::DrawListWrapper& dl,
                    const InputState& input, float delta_time);
    std::string label_;
    std::int32_t key_{0};                         // +332 (CS:GO ButtonCode_t, 0 = unbound)
    KeybindMode mode_{KeybindMode::off};          // +336 (0x40446608 defaults to Always Off = 4)
    bool listening_{false};                       // +348
    bool popup_open_{false};                      // +349
    bool key_only_{false};                        // +368
    bool limit_modes_{false};                     // +369 (hides Hold Off / On in RMB popup)
    bool toggled_{false};
    float open_alpha_{0.0f};                      // +356
    float sep_alpha_{0.0f};                       // +360
    Rect2i badge_rect_{};
    std::int32_t popup_h_{0};
    std::int32_t small_font_h_{12};
};

// Reconstructed from sub_40446FB0 / sub_4044D220 / sub_4044DD90 / sub_4044EB40.
class MultiCombo : public Element {
public:
    using Item = std::pair<std::string, bool>;

    MultiCombo() = default;
    MultiCombo(std::string label, std::vector<Item> items) noexcept;

    [[nodiscard]] std::string_view label() const noexcept override { return label_; }
    [[nodiscard]] const std::vector<Item>& items() const noexcept { return items_; }
    [[nodiscard]] std::vector<Item>& items() noexcept { return items_; }

    [[nodiscard]] bool is_selected(std::size_t idx) const noexcept;
    void set_selected(std::size_t idx, bool selected) noexcept;

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override {
        return (display_label().empty() ? 0 : 17) + 20 + 8;
    }
    void draw_overlay(const render::DrawListWrapper& dl, const InputState& input) override;
    void reset_focus(bool recursive) noexcept override;

private:
    std::string label_;
    std::vector<Item> items_;
    bool open_{false};
    float open_alpha_{0.0f};
    std::int32_t scroll_offset_{0};
    float marquee_phase_{0.0f};
    Rect2i popup_box_{};
};

} // namespace primordial::ui
