#pragma once

#include "primordial/render/draw_list.hpp"
#include "primordial/ui/checkbox.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace primordial::ui {

// Reconstructed from sub_4045C760 (c_textbox).
class Textbox : public Element {
public:
    Textbox() = default;
    explicit Textbox(std::string label, std::string placeholder = "Enter Text",
                     std::string default_text = {}, bool search_style = false) noexcept;

    [[nodiscard]] const std::string& text() const noexcept { return text_; }
    [[nodiscard]] std::string_view text_value() const noexcept override { return text_; }
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }
    void set_text(std::string value) noexcept { text_ = std::move(value); }
    void clear_text() noexcept override {
        text_.clear();
        all_selected_ = false;
    }

    [[nodiscard]] const std::string& placeholder() const noexcept { return placeholder_; }
    void set_placeholder(std::string value) noexcept { placeholder_ = std::move(value); }

    [[nodiscard]] bool focused() const noexcept { return focused_; }
    void set_focused(bool state) noexcept;

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override {
        return (display_label().empty() ? 0 : 17) + (search_style_ ? 25 : 20) + 8;
    }
    void reset_focus(bool recursive) noexcept override;

private:
    void snapshot_key_states() noexcept;
    void handle_keyboard_input(float delta_time) noexcept;

    std::string label_;
    std::string placeholder_{"Enter Text"};
    std::string text_;
    bool search_style_{false};
    bool focused_{false};
    bool all_selected_{false};
    float cursor_timer_{0.0f};
    float backspace_hold_{0.0f};
    float backspace_repeat_{0.0f};
    std::array<bool, 256> prev_keys_{};
};

// Reconstructed from sub_40436510 (c_colorpicker).
class ColorPicker : public Element {
public:
    enum class Mode : std::uint8_t {
        solid = 0,
        rainbow = 1,
        pulse = 2,
    };

    ColorPicker() = default;
    explicit ColorPicker(std::string label,
                         render::Color4u8 default_color = render::Color4u8{193, 154, 164, 255},
                         bool show_alpha = true) noexcept;

    [[nodiscard]] render::Color4u8 color() const noexcept { return color_; }
    [[nodiscard]] render::Color4u8 color2() const noexcept { return color2_; }
    [[nodiscard]] render::Color4u8 animated_color(const InputState& input) const noexcept;
    void set_color(render::Color4u8 col) noexcept;
    void set_color2(render::Color4u8 col) noexcept;
    void reset_to_default() noexcept;

    [[nodiscard]] Mode mode() const noexcept { return mode_; }
    void set_mode(Mode m) noexcept;
    [[nodiscard]] float rainbow_speed() const noexcept { return rainbow_speed_; }
    [[nodiscard]] float rainbow_sat() const noexcept { return rainbow_sat_; }
    [[nodiscard]] float rainbow_val() const noexcept { return rainbow_val_; }
    [[nodiscard]] float rainbow_alpha() const noexcept { return rainbow_alpha_; }
    [[nodiscard]] float pulse_speed() const noexcept { return pulse_speed_; }
    void set_rainbow_params(float speed, float sat, float val, float alpha) noexcept;
    void set_pulse_speed(float speed) noexcept;

    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    [[nodiscard]] bool open() const noexcept { return open_; }
    void set_open(bool state) noexcept;

    [[nodiscard]] Point2i inline_size(const render::DrawListWrapper& dl) const noexcept override;
    void draw_inline(Point2i pos, std::int32_t row_h, const render::DrawListWrapper& dl,
                     const InputState& input, float delta_time) override;
    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 24; }
    void draw_overlay(const render::DrawListWrapper& dl, const InputState& input) override;
    void reset_focus(bool recursive) noexcept override;

private:
    enum class DragTarget : std::uint8_t {
        none = 0,
        sv = 1,
        hue = 2,
        alpha = 3,
        rainbow_speed = 4,
        rainbow_sat = 5,
        rainbow_val = 6,
        pulse_speed = 7,
    };

    void draw_swatch(Point2i swatch_pos, bool row_hovered, const render::DrawListWrapper& dl,
                     const InputState& input, float delta_time);
    [[nodiscard]] render::Color4u8& active_editable_color() noexcept;
    [[nodiscard]] const render::Color4u8& active_editable_color() const noexcept;
    void sync_hsv_from_color() noexcept;
    void sync_color_from_hsv() noexcept;
    void begin_hex_edit() noexcept;
    void handle_hex_keyboard() noexcept;
    void commit_hex_edit() noexcept;

    std::string label_;
    render::Color4u8 color_{193, 154, 164, 255};
    render::Color4u8 color2_{193, 154, 164, 255};
    render::Color4u8 default_color_{193, 154, 164, 255};
    Mode mode_{Mode::solid};
    int active_pulse_color_{0};
    float rainbow_speed_{0.5f};
    float rainbow_sat_{1.0f};
    float rainbow_val_{1.0f};
    float rainbow_alpha_{1.0f};
    float pulse_speed_{0.5f};
    float h_{0.0f};
    float s_{0.0f};
    float v_{1.0f};
    float a_{1.0f};
    bool show_alpha_{true};
    bool open_{false};
    bool swatch_hovered_{false};
    bool hex_editing_{false};
    bool picking_color_{false};
    float open_alpha_{0.0f};
    DragTarget drag_{DragTarget::none};
    Point2i popup_anchor_{};
    Point2i swatch_rect_pos_{};
    std::int32_t row_width_{160};
    std::string hex_input_;
    std::array<bool, 256> prev_hex_keys_{};
};

} // namespace primordial::ui
