#include "primordial/ui/input.hpp"
#include "primordial/render/draw_list.hpp"

#include <algorithm>
#include <cmath>

namespace primordial::ui {

namespace {
render::Color4u8 g_accent_color{193, 154, 164, 255}; // 0x40766034 (#C19AA4)
constexpr float kPi = 3.14159265358979323846f;
} // namespace

float ease_inout_sine(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return 0.5f * (1.0f + std::sinf(kPi * (t - 0.5f)));
}

render::Color4u8 accent_color() noexcept {
    return g_accent_color;
}

void set_accent_color(render::Color4u8 col) noexcept {
    g_accent_color = col;
}

void InputState::clear_frame_overlays() const noexcept {
    cursor_ = CursorType::arrow;
    tooltip_.active = false;
    warning_.active = false;
    hover_badge_.active = false;
}

void InputState::submit_tooltip(Point2i anchor, const std::vector<std::string>& lines,
                                float alpha) const noexcept {
    if (lines.empty() || alpha <= 0.0f) {
        return;
    }
    tooltip_.active = true;
    tooltip_.anchor = anchor;
    tooltip_.lines = lines;
    tooltip_.alpha = std::clamp(alpha, 0.0f, 1.0f);
}

void InputState::submit_warning(Point2i anchor, const std::vector<std::string>& lines,
                                float alpha) const noexcept {
    if (lines.empty() || alpha <= 0.0f) {
        return;
    }
    warning_.active = true;
    warning_.anchor = anchor;
    warning_.lines = lines;
    warning_.alpha = std::clamp(alpha, 0.0f, 1.0f);
}

void InputState::trigger_toast(Point2i anchor, std::string text) const noexcept {
    toast_.active = true;
    toast_.text = std::move(text);
    toast_.timer = 1.0f;
    toast_anchor_ = anchor;
}

void InputState::submit_hover_badge(Point2i pos, Point2i size,
                                    std::string_view text) const noexcept {
    if (text.empty()) {
        return;
    }
    hover_badge_.active = true;
    hover_badge_.pos = pos;
    hover_badge_.size = size;
    hover_badge_.text.assign(text);
}

void InputState::deliver_picked_color(std::uint8_t r, std::uint8_t g,
                                      std::uint8_t b) const noexcept {
    if (!picking_color_owner_) {
        return;
    }
    picked_r_ = r;
    picked_g_ = g;
    picked_b_ = b;
    picked_color_ready_ = true;
    pick_cancelled_ = false;
}

void InputState::cancel_color_pick() const noexcept {
    if (!picking_color_owner_) {
        return;
    }
    picked_color_ready_ = false;
    pick_cancelled_ = true;
}

bool InputState::consume_picked_color(void* owner, std::uint8_t& r, std::uint8_t& g,
                                      std::uint8_t& b, bool& cancelled) const noexcept {
    cancelled = false;
    if (picking_color_owner_ != owner) {
        return false;
    }
    if (pick_cancelled_) {
        picking_color_owner_ = nullptr;
        pick_cancelled_ = false;
        cancelled = true;
        return false;
    }
    if (!picked_color_ready_) {
        return false;
    }
    r = picked_r_;
    g = picked_g_;
    b = picked_b_;
    picked_color_ready_ = false;
    picking_color_owner_ = nullptr;
    return true;
}

void InputState::step_toast(float delta_time) const noexcept {
    if (!toast_.active) {
        return;
    }
    toast_.timer -= delta_time * 1.5f;
    if (toast_.timer <= 0.0f) {
        toast_.timer = 0.0f;
        toast_.active = false;
    }
}

void InputState::set_key_state(std::int32_t button_code, std::int32_t state) noexcept {
    const auto clamped = static_cast<std::size_t>(std::clamp(button_code, 0, 113));
    key_states_[clamped] = state;
}

void InputState::end_frame() noexcept {
    for (auto& state : key_states_) {
        if (state == 1) {
            state = 2;
        }
    }
}

void InputState::reset_keys() noexcept {
    key_states_.fill(0);
}

bool InputState::is_key_pressed(std::int32_t button_code) const noexcept {
    const auto clamped = static_cast<std::size_t>(std::clamp(button_code, 0, 113));
    return key_states_[clamped] == 1; // 0x404688A0: dword_40CCC500[v6 + 338] == 1
}

bool InputState::is_key_down(std::int32_t button_code) const noexcept {
    const auto clamped = static_cast<std::size_t>(std::clamp(button_code, 0, 113));
    return key_states_[clamped] != 0;
}

bool InputState::is_mouse_in_rect(Point2i pos, Point2i size) const noexcept {
    // 0x40468950: relative to mouse_pos_
    return mouse_pos_.x >= pos.x && mouse_pos_.y >= pos.y && mouse_pos_.x < (pos.x + size.x) &&
           mouse_pos_.y < (pos.y + size.y);
}

} // namespace primordial::ui
