#pragma once

#include "primordial/ui/checkbox.hpp"

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace primordial::ui {

// Reconstructed from sub_404512E0 (c_slider).
class Slider : public Element {
public:
    Slider(std::string label, float min_val, float max_val, float default_val,
           std::string suffix = {}) noexcept;

    [[nodiscard]] float value() const noexcept { return value_; }
    void set_value(float v) noexcept;
    void set_step(float step) noexcept;
    void set_value_alias(float val, std::string text);
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 36; }
    void reset_focus(bool recursive) noexcept override;

private:
    [[nodiscard]] float normalized_value() const noexcept;
    [[nodiscard]] float snap_value(float v) const noexcept;
    [[nodiscard]] int precision() const noexcept;
    [[nodiscard]] std::size_t max_edit_digits() const noexcept;
    void begin_value_edit() noexcept;
    void cancel_value_edit() noexcept;
    void commit_value_edit() noexcept;
    void handle_value_keyboard(float delta_time) noexcept;

    std::string label_;
    std::string suffix_;
    float min_val_{0.0f};
    float max_val_{100.0f};
    float step_{1.0f};
    float value_{0.0f};
    bool dragging_{false};
    bool editing_text_{false};
    bool all_selected_{false};
    std::string edit_text_;
    float edit_cursor_timer_{0.0f};
    float backspace_hold_{0.0f};
    float backspace_repeat_{0.0f};
    std::array<bool, 256> prev_edit_keys_{};
    float visual_frac_{-1.0f};
    float anim_start_frac_{0.0f};
    float anim_target_frac_{0.0f};
    float anim_elapsed_{0.25f};
    std::vector<std::pair<float, std::string>> value_aliases_;
};

// Reconstructed from sub_4044D220 (c_combobox).
class Combobox : public Element {
public:
    Combobox(std::string label, std::vector<std::string> items,
             std::size_t default_idx = 0) noexcept;

    [[nodiscard]] std::size_t selected_index() const noexcept { return selected_; }
    void set_selected_index(std::size_t idx) noexcept;
    [[nodiscard]] const std::vector<std::string>& items() const noexcept { return items_; }
    void set_items(std::vector<std::string> items) noexcept;
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 45; }
    void draw_overlay(const render::DrawListWrapper& dl, const InputState& input) override;
    void reset_focus(bool recursive) noexcept override;

private:
    std::string label_;
    std::vector<std::string> items_;
    std::size_t selected_{0};
    bool open_{false};
    float open_alpha_{0.0f};
    std::int32_t scroll_offset_{0};
    Rect2i popup_box_{};
};

// Reconstructed from sub_40433B30 (c_button).
class Button : public Element {
public:
    using Callback = std::function<void()>;

    explicit Button(std::string label, Callback on_click = {},
                    bool require_confirm = false) noexcept;
    void set_on_click(Callback on_click) noexcept { on_click_ = std::move(on_click); }
    void set_require_confirm(bool confirm) noexcept { require_confirm_ = confirm; }
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 30; }
    void reset_focus(bool recursive) noexcept override;

private:
    std::string label_;
    Callback on_click_;
    bool require_confirm_{false};
    bool confirming_{false};
    float confirm_alpha_{0.0f};
};

// Reconstructed from sub_40435280 / sub_40434770 (c_button_row).
class ButtonRow : public Element {
public:
    ButtonRow(std::string label, std::vector<std::string> items,
              std::size_t default_idx = 0) noexcept;

    [[nodiscard]] std::size_t selected_index() const noexcept { return selected_; }
    void set_selected_index(std::size_t idx) noexcept;
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }
    [[nodiscard]] bool is_top_flush() const noexcept override { return true; }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 32; }

private:
    std::string label_;
    std::vector<std::string> items_;
    std::size_t selected_{0};
    std::vector<float> item_hover_alphas_;
};

// Reconstructed from sub_4044A8C0 / sub_40446FB0 (c_listbox).
class Listbox : public Element {
public:
    Listbox(std::string label, std::vector<std::string> items, std::size_t default_idx = 0,
            std::int32_t visible_rows = 6) noexcept;

    [[nodiscard]] std::size_t selected_index() const noexcept { return selected_; }
    void set_selected_index(std::size_t idx) noexcept;
    [[nodiscard]] const std::vector<std::string>& items() const noexcept { return items_; }
    void set_items(std::vector<std::string> items) noexcept;
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override {
        const bool show_label = !display_label().empty();
        return (show_label ? 17 : 0) + (visible_rows_ * 18 + 4) + 8;
    }

private:
    std::string label_;
    std::vector<std::string> items_;
    std::size_t selected_{0};
    std::int32_t visible_rows_{6};
    std::int32_t scroll_offset_{0};
    float marquee_phase_{0.0f};
};

} // namespace primordial::ui
