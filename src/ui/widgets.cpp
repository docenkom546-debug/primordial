#include "primordial/ui/widgets.hpp"
#include "primordial/render/draw_list.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace primordial::ui {

namespace {
constexpr std::int32_t kButtonMouseLeft = 107;
constexpr std::int32_t kButtonMouseRight = 108;
constexpr std::int32_t kButtonEscape = 70;
constexpr float kSliderAnimDuration = 0.25f; // 0x40646DE0
#define kAccent (primordial::ui::accent_color())
inline render::Color4u8 kAccentDarkFn() noexcept {
    const auto a = primordial::ui::accent_color();
    return {a.r, a.g, a.b, 150};
}
#define kAccentDark (kAccentDarkFn())

[[nodiscard]] bool is_vk_down(int vk) noexcept {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
} // namespace

Slider::Slider(std::string label, float min_val, float max_val, float default_val,
               std::string suffix) noexcept
    : label_(std::move(label)), suffix_(std::move(suffix)), min_val_(min_val),
      max_val_(max_val), value_(std::clamp(default_val, min_val, max_val)) {
    const float f = normalized_value();
    visual_frac_ = f;
    anim_start_frac_ = f;
    anim_target_frac_ = f;
}

float Slider::normalized_value() const noexcept {
    return (max_val_ > min_val_)
               ? std::clamp((value_ - min_val_) / (max_val_ - min_val_), 0.0f, 1.0f)
               : 0.0f;
}

void Slider::set_value(float v) noexcept {
    const float clamped = snap_value(v);
    if (std::fabs(clamped - value_) < 1e-5f) {
        return;
    }
    value_ = clamped;
    const float target = normalized_value();
    if (visual_frac_ < 0.0f) {
        visual_frac_ = target;
        anim_start_frac_ = target;
        anim_target_frac_ = target;
        anim_elapsed_ = kSliderAnimDuration;
    } else {
        anim_start_frac_ = visual_frac_;
        anim_target_frac_ = target;
        anim_elapsed_ = 0.0f;
    }
}

void Slider::set_step(float step) noexcept {
    step_ = (step > 0.0f && std::isfinite(step)) ? step : 1.0f;
    value_ = snap_value(value_);
}

float Slider::snap_value(float v) const noexcept {
    const float clamped = std::clamp(v, min_val_, max_val_);
    const float snapped = (step_ > 0.0f) ? (std::round(clamped / step_) * step_) : clamped;
    const float clean = (std::fabs(snapped) < 1e-6f) ? 0.0f : snapped;
    return std::clamp(clean, min_val_, max_val_);
}

int Slider::precision() const noexcept {
    if (step_ >= 0.999f) {
        return 0;
    }
    if (step_ >= 0.099f) {
        return 1;
    }
    return 2;
}

void Slider::set_value_alias(float val, std::string text) {
    for (auto& entry : value_aliases_) {
        if (std::fabs(entry.first - val) < 0.001f) {
            entry.second = std::move(text);
            return;
        }
    }
    value_aliases_.emplace_back(val, std::move(text));
}

std::size_t Slider::max_edit_digits() const noexcept {
    const auto count_digits = [](float v) noexcept -> std::size_t {
        long long iv = static_cast<long long>(std::llround(std::fabs(v)));
        std::size_t digits = 1;
        while (iv >= 10) {
            iv /= 10;
            ++digits;
        }
        return digits;
    };
    const int prec = precision();
    const std::size_t frac_extra = (prec > 0) ? (1u + static_cast<std::size_t>(prec)) : 0u;
    return std::max<std::size_t>(1, std::max(count_digits(min_val_), count_digits(max_val_))) +
           frac_extra;
}

void Slider::begin_value_edit() noexcept {
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%.*f", precision(), value_);
    edit_text_ = buf;
    editing_text_ = true;
    all_selected_ = true;
    edit_cursor_timer_ = 0.0f;
    backspace_hold_ = 0.0f;
    backspace_repeat_ = 0.0f;
    for (int vk = 0; vk < 256; ++vk) {
        prev_edit_keys_[static_cast<std::size_t>(vk)] = is_vk_down(vk);
    }
}

void Slider::cancel_value_edit() noexcept {
    editing_text_ = false;
    all_selected_ = false;
    edit_text_.clear();
    backspace_hold_ = 0.0f;
    backspace_repeat_ = 0.0f;
}

void Slider::commit_value_edit() noexcept {
    if (edit_text_.empty() || edit_text_ == "-" || edit_text_ == "." || edit_text_ == "-.") {
        set_value(0.0f);
    } else {
        char* end_ptr = nullptr;
        const float parsed = std::strtof(edit_text_.c_str(), &end_ptr);
        if (end_ptr != edit_text_.c_str() && std::isfinite(parsed)) {
            set_value(parsed);
        }
    }
    cancel_value_edit();
}

void Slider::handle_value_keyboard(float delta_time) noexcept {
    auto consume_edge = [this](int vk) noexcept -> bool {
        const bool down = is_vk_down(vk);
        const auto idx = static_cast<std::size_t>(vk);
        const bool pressed = down && !prev_edit_keys_[idx];
        prev_edit_keys_[idx] = down;
        return pressed;
    };

    if (consume_edge(VK_RETURN)) {
        commit_value_edit();
        return;
    }
    if (consume_edge(VK_ESCAPE)) {
        cancel_value_edit();
        return;
    }

    if (is_vk_down(VK_CONTROL) && consume_edge('A')) {
        all_selected_ = true;
    }

    const bool back_down = is_vk_down(VK_BACK);
    const bool back_pressed = back_down && !prev_edit_keys_[VK_BACK];
    if (back_pressed) {
        if (all_selected_) {
            edit_text_.clear();
            all_selected_ = false;
        } else if (!edit_text_.empty()) {
            edit_text_.pop_back();
        }
        edit_cursor_timer_ = 0.0f;
        backspace_hold_ = 0.0f;
        backspace_repeat_ = 0.0f;
    } else if (back_down) {
        backspace_hold_ += delta_time;
        if (backspace_hold_ >= 0.40f) {
            backspace_repeat_ += delta_time;
            while (backspace_repeat_ >= 0.045f) {
                backspace_repeat_ -= 0.045f;
                if (!edit_text_.empty()) {
                    edit_text_.pop_back();
                    edit_cursor_timer_ = 0.0f;
                }
            }
        }
    } else {
        backspace_hold_ = 0.0f;
        backspace_repeat_ = 0.0f;
    }
    prev_edit_keys_[VK_BACK] = back_down;

    if (consume_edge(VK_OEM_MINUS) || consume_edge(VK_SUBTRACT)) {
        if (min_val_ < 0.0f && (all_selected_ || edit_text_.empty())) {
            if (all_selected_) {
                edit_text_.clear();
                all_selected_ = false;
            }
            edit_text_.push_back('-');
            edit_cursor_timer_ = 0.0f;
        }
    }

    auto push_digit = [&](char ch) noexcept {
        if (all_selected_) {
            edit_text_.clear();
            all_selected_ = false;
        }
        std::size_t digit_count = edit_text_.size();
        if (!edit_text_.empty() && edit_text_[0] == '-') {
            --digit_count;
        }
        if (digit_count < max_edit_digits()) {
            edit_text_.push_back(ch);
            edit_cursor_timer_ = 0.0f;
        }
    };

    const bool shift = is_vk_down(VK_SHIFT);
    for (int vk = '0'; vk <= '9'; ++vk) {
        if (consume_edge(vk) && !shift) {
            push_digit(static_cast<char>(vk));
        }
    }
    for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk) {
        if (consume_edge(vk)) {
            push_digit(static_cast<char>('0' + (vk - VK_NUMPAD0)));
        }
    }
    if (precision() > 0 && ((consume_edge(VK_OEM_PERIOD) && !shift) || consume_edge(VK_DECIMAL))) {
        if (all_selected_) {
            edit_text_.clear();
            all_selected_ = false;
        }
        if (edit_text_.find('.') == std::string::npos) {
            if (edit_text_.empty() || edit_text_ == "-") {
                edit_text_.push_back('0');
            }
            push_digit('.');
        }
    }
}

void Slider::reset_focus(bool recursive) noexcept {
    if (dragging_) {
        dragging_ = false;
        anim_start_frac_ = visual_frac_;
        anim_target_frac_ = normalized_value();
        anim_elapsed_ = 0.0f;
    }
    cancel_value_edit();
    Element::reset_focus(recursive);
}

std::int32_t Slider::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                          const InputState& input, float delta_time) {
    constexpr std::int32_t kLabelH = 16;
    constexpr std::int32_t kBarH = 10;

    draw_inline_children(pos, width, kLabelH, dl, input, delta_time);
    const std::string_view disp = display_label();
    dl.add_text({pos.x + 1, pos.y + kLabelH / 2}, render::Color4u8::from_abgr(0xFFD2D2D2u),
                disp, render::TextAlign::center_y);

    auto format_val_part = [&]() -> std::string {
        if (editing_text_) {
            return std::string("- ") + edit_text_ + suffix_;
        }
        std::string alias_text;
        for (const auto& entry : value_aliases_) {
            if (std::fabs(value_ - entry.first) < 0.001f) {
                alias_text = entry.second;
                break;
            }
        }
        char val_buf[64]{};
        const char* val_str = val_buf;
        if (!alias_text.empty()) {
            val_str = alias_text.c_str();
        } else {
            std::snprintf(val_buf, sizeof(val_buf), "%.*f%s", precision(), value_, suffix_.c_str());
        }
        return std::string("- ") + val_str;
    };

    std::string val_part = format_val_part();
    std::string full_str = std::string(disp) + " " + val_part;
    std::int32_t full_w = dl.calc_text_size(full_str).x;
    std::int32_t tail_w = dl.calc_text_size(val_part).x;
    std::int32_t val_x = pos.x + (full_w - tail_w);
    const Point2i val_rect_pos{val_x, pos.y};
    const Point2i val_rect_size{std::max<std::int32_t>(tail_w + 4, 24), kLabelH};

    const bool can_interact = input.input_allowed() && !input.active_popup();
    bool val_hovered = false;
    bool suppress_bar_click = false;

    if (editing_text_) {
        if (!can_interact || input.is_key_pressed(kButtonMouseRight) ||
            input.is_key_pressed(kButtonEscape) ||
            (!input.is_mouse_in_rect(val_rect_pos, val_rect_size) &&
             input.is_key_pressed(kButtonMouseLeft))) {
            cancel_value_edit();
        } else {
            if (input.is_mouse_in_rect(val_rect_pos, val_rect_size) &&
                input.is_key_pressed(kButtonMouseLeft)) {
                all_selected_ = false;
            }
            edit_cursor_timer_ += std::max(0.0f, delta_time);
            if (edit_cursor_timer_ >= 1.0f) {
                edit_cursor_timer_ -= std::floor(edit_cursor_timer_);
            }
            handle_value_keyboard(delta_time);
        }
        if (editing_text_) {
            input.set_capturing_keyboard(true);
            input.set_cursor(CursorType::text);
        }
        val_part = format_val_part();
        full_str = std::string(disp) + " " + val_part;
        full_w = dl.calc_text_size(full_str).x;
        tail_w = dl.calc_text_size(val_part).x;
        val_x = pos.x + (full_w - tail_w);
    } else {
        val_hovered = can_interact && !dragging_ &&
                      input.is_mouse_in_rect(val_rect_pos, val_rect_size);
        if (val_hovered) {
            input.set_cursor(CursorType::text);
            if (input.is_key_pressed(kButtonMouseLeft)) {
                begin_value_edit();
                suppress_bar_click = true;
                input.set_capturing_keyboard(true);
                val_part = format_val_part();
                full_str = std::string(disp) + " " + val_part;
                full_w = dl.calc_text_size(full_str).x;
                tail_w = dl.calc_text_size(val_part).x;
                val_x = pos.x + (full_w - tail_w);
            }
        }
    }

    if (editing_text_) {
        const std::int32_t dash_w = dl.calc_text_size("- ").x;
        const std::int32_t num_x = val_x + 1 + dash_w;
        const std::int32_t num_w = dl.calc_text_size(edit_text_).x;
        dl.add_text({val_x + 1, pos.y + kLabelH / 2},
                    render::Color4u8::from_abgr(0xFFBEBEBEu), "- ",
                    render::TextAlign::center_y);
        if (!edit_text_.empty()) {
            dl.add_text({num_x, pos.y + kLabelH / 2},
                        render::Color4u8::from_abgr(0xFFD2D2D2u), edit_text_,
                        render::TextAlign::center_y);
        }
        if (edit_cursor_timer_ < 0.55f) {
            dl.add_filled_rect({num_x + num_w + 1, pos.y + 3}, {2, kLabelH - 6}, kAccent);
        }
        if (!suffix_.empty()) {
            dl.add_text({num_x + num_w + 4, pos.y + kLabelH / 2},
                        render::Color4u8::from_abgr(0xFF7F7F7Fu), suffix_,
                        render::TextAlign::center_y);
        }
        draw_badges({val_x + tail_w + 6, pos.y + kLabelH / 2}, kLabelH, dl, input, delta_time);
    } else {
        const auto val_col = val_hovered ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                         : render::Color4u8::from_abgr(0xFF7F7F7Fu);
        dl.add_text({val_x + 1, pos.y + kLabelH / 2}, val_col, val_part,
                    render::TextAlign::center_y);
        draw_badges({val_x + tail_w + 3, pos.y + kLabelH / 2}, kLabelH, dl, input, delta_time);
    }

    const Point2i bar_pos{pos.x, pos.y + kLabelH + 2};
    const Point2i bar_size{width, kBarH};
    bounds_ = {bar_pos.x, bar_pos.y, bar_size.x, bar_size.y};

    const bool hovered = !editing_text_ && !val_hovered &&
                         input.is_mouse_in_rect({bar_pos.x, bar_pos.y - 3},
                                                {bar_size.x, bar_size.y + 6});
    if ((hovered && can_interact) || dragging_) {
        input.set_cursor(CursorType::hand);
    }
    const bool just_pressed =
        !editing_text_ && !suppress_bar_click && hovered && can_interact &&
        input.is_key_pressed(kButtonMouseLeft);
    if (just_pressed) {
        dragging_ = true;
    }
    if (dragging_) {
        if (input.is_key_down(kButtonMouseLeft)) {
            const float t = std::clamp(
                static_cast<float>(input.mouse_pos().x - (bar_pos.x + 2)) /
                    static_cast<float>(std::max(1, bar_size.x - 4)),
                0.0f, 1.0f);
            value_ = snap_value(min_val_ + t * (max_val_ - min_val_));
            anim_target_frac_ = (value_ == 0.0f && min_val_ >= 0.0f) ? 0.0f : t;
            if (just_pressed) {
                anim_start_frac_ = visual_frac_;
                anim_elapsed_ = 0.0f;
            }
        } else {
            dragging_ = false;
            anim_start_frac_ = visual_frac_;
            anim_target_frac_ = normalized_value();
            anim_elapsed_ = 0.0f;
        }
    }

    const float snapped_frac = normalized_value();
    if (!dragging_ && anim_elapsed_ >= kSliderAnimDuration) {
        if (std::fabs(anim_target_frac_ - snapped_frac) > 1e-4f) {
            anim_start_frac_ = visual_frac_;
            anim_target_frac_ = snapped_frac;
            anim_elapsed_ = 0.0f;
        }
    }

    if (visual_frac_ < 0.0f) {
        visual_frac_ = snapped_frac;
        anim_start_frac_ = snapped_frac;
        anim_target_frac_ = snapped_frac;
        anim_elapsed_ = kSliderAnimDuration;
    } else if (anim_elapsed_ < kSliderAnimDuration) {
        anim_elapsed_ = std::min(kSliderAnimDuration, anim_elapsed_ + std::max(0.0f, delta_time));
        const float k = ease_inout_sine(anim_elapsed_ / kSliderAnimDuration);
        visual_frac_ = anim_start_frac_ + (anim_target_frac_ - anim_start_frac_) * k;
    } else {
        visual_frac_ = anim_target_frac_;
    }

    const float h_step =
        ((hovered && can_interact) || dragging_) ? (delta_time * 6.0f) : -(delta_time * 6.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + h_step, 0.0f, 1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu),
                                               hover_t);
    dl.add_filled_rounded_rect(bar_pos, bar_size, border_col, 4.0f);
    dl.add_filled_rounded_rect({bar_pos.x + 1, bar_pos.y + 1}, {bar_size.x - 2, bar_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 4.0f);

    const std::int32_t track_w = std::max(1, bar_size.x - 4);
    const float frac = std::clamp(visual_frac_, 0.0f, 1.0f);
    const std::int32_t knob_x =
        bar_pos.x + 2 + static_cast<std::int32_t>(std::round(frac * static_cast<float>(track_w)));

    if (min_val_ < 0.0f && max_val_ > 0.0f) {
        const float abs_min = std::fabs(min_val_);
        const std::int32_t zero_x =
            bar_pos.x + 2 +
            static_cast<std::int32_t>((static_cast<float>(track_w) / (abs_min + max_val_)) * abs_min);
        const std::int32_t x0 = std::min(zero_x, knob_x);
        const std::int32_t x1 = std::max(zero_x, knob_x);
        if (x1 > x0) {
            dl.add_gradient_rect({x0, bar_pos.y + 2}, {x1 - x0, bar_size.y - 4}, kAccent,
                                 kAccentDark, false);
        }
        dl.add_filled_rect({zero_x - 1, bar_pos.y}, {2, bar_size.y}, border_col);
    } else if (knob_x > bar_pos.x + 2) {
        dl.add_gradient_rect({bar_pos.x + 2, bar_pos.y + 2},
                             {knob_x - (bar_pos.x + 2), bar_size.y - 4}, kAccent, kAccentDark,
                             false);
    }

    // Re-stroke rounded frame over fill edges (0x404512e0:506..512)
    dl.add_outlined_rect(bar_pos, bar_size, border_col, 4.0f, 0);
    dl.add_outlined_rect({bar_pos.x + 1, bar_pos.y + 1}, {bar_size.x - 2, bar_size.y - 2},
                         render::Color4u8::from_abgr(0xFF1D1D1Du), 4.0f, 0);

    dl.add_filled_rounded_rect({knob_x - 3, bar_pos.y - 1}, {6, bar_size.y + 2},
                               render::Color4u8::from_abgr(0xE6272727u), 4.0f);
    dl.add_filled_rounded_rect({knob_x - 2, bar_pos.y}, {4, bar_size.y},
                               render::Color4u8::from_abgr(0xFFA0A0A0u), 4.0f);

    return kLabelH + 2 + kBarH + 8;
}

Combobox::Combobox(std::string label, std::vector<std::string> items,
                   std::size_t default_idx) noexcept
    : label_(std::move(label)), items_(std::move(items)),
      selected_(items_.empty() ? 0 : std::min(default_idx, items_.size() - 1)) {}

void Combobox::set_selected_index(std::size_t idx) noexcept {
    if (!items_.empty()) {
        selected_ = std::min(idx, items_.size() - 1);
    }
}

void Combobox::set_items(std::vector<std::string> items) noexcept {
    items_ = std::move(items);
    if (items_.empty()) {
        selected_ = 0;
        scroll_offset_ = 0;
    } else {
        selected_ = std::min(selected_, items_.size() - 1);
    }
}

void Combobox::reset_focus(bool recursive) noexcept {
    open_ = false;
    open_alpha_ = 0.0f;
    Element::reset_focus(recursive);
}

std::int32_t Combobox::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                            const InputState& input, float delta_time) {
    constexpr std::int32_t kLabelH = 16;
    constexpr std::int32_t kBoxH = 20;

    draw_inline_children(pos, width, kLabelH, dl, input, delta_time);
    const std::string_view disp = display_label();
    dl.add_text({pos.x + 1, pos.y + kLabelH / 2}, render::Color4u8::from_abgr(0xFFD2D2D2u),
                disp, render::TextAlign::center_y);
    const std::int32_t label_w = dl.calc_text_size(disp).x;
    draw_badges({pos.x + 1 + label_w, pos.y + kLabelH / 2}, kLabelH, dl, input, delta_time);

    const Point2i box_pos{pos.x, pos.y + kLabelH + 1};
    const Point2i box_size{width, kBoxH};
    bounds_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};
    popup_box_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};

    const bool can_open = input.input_allowed() && (!input.active_popup() || input.active_popup() == this);
    const bool hovered = input.is_mouse_in_rect(box_pos, box_size);
    if (hovered && can_open) {
        input.set_cursor(CursorType::hand);
    }
    if (hovered && can_open && input.is_key_pressed(kButtonMouseLeft)) {
        open_ = !open_;
        input.set_active_popup((open_ || open_alpha_ > 0.0f) ? this : nullptr);
    }

    const float h_step = ((hovered && can_open) || open_) ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + h_step, 0.0f, 1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    const float o_step = open_ ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    open_alpha_ = std::clamp(open_alpha_ + o_step, 0.0f, 1.0f);

    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu), hover_t);
    dl.add_filled_rounded_rect(box_pos, box_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({box_pos.x + 1, box_pos.y + 1}, {box_size.x - 2, box_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);

    if (!items_.empty()) {
        dl.add_text({box_pos.x + 6, box_pos.y + kBoxH / 2},
                    render::Color4u8::from_abgr(0xFF7F7F7Fu), items_[selected_],
                    render::TextAlign::center_y);
    }

    // 5/3/1 triangle chevron on right (0x4044F2B0:261..325): down when closed, up when open.
    const auto chev_col = open_ ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                                     render::Color4u8::from_abgr(0xFFBEBEBEu),
                                                     hover_t);
    const std::int32_t cx = box_pos.x + box_size.x;
    const std::int32_t cy = box_pos.y + kBoxH / 2;
    if (open_) {
        dl.add_filled_rect({cx - 12, cy + 1}, {5, 1}, chev_col);
        dl.add_filled_rect({cx - 11, cy}, {3, 1}, chev_col);
        dl.add_filled_rect({cx - 10, cy - 1}, {1, 1}, chev_col);
    } else {
        dl.add_filled_rect({cx - 12, cy - 1}, {5, 1}, chev_col);
        dl.add_filled_rect({cx - 11, cy}, {3, 1}, chev_col);
        dl.add_filled_rect({cx - 10, cy + 1}, {1, 1}, chev_col);
    }

    if (open_ || open_alpha_ > 0.0f) {
        input.set_active_popup(this);
    } else if (input.active_popup() == this) {
        input.set_active_popup(nullptr);
    }

    return kLabelH + 1 + kBoxH + 8;
}

void Combobox::draw_overlay(const render::DrawListWrapper& dl, const InputState& input) {
    if (items_.empty() || (!open_ && open_alpha_ <= 0.0f)) {
        if (input.active_popup() == this) {
            input.set_active_popup(nullptr);
        }
        return;
    }

    const float open_t = ease_inout_sine(open_alpha_);
    const float hover_t = ease_inout_sine(hover_alpha_);
    constexpr std::int32_t kItemH = 18;
    constexpr std::size_t kMaxVisible = 7;
    const std::size_t vis_count = std::min(items_.size(), kMaxVisible);
    const std::int32_t full_popup_h = static_cast<std::int32_t>(vis_count) * kItemH + 6;
    const std::int32_t anim_popup_h = static_cast<std::int32_t>(static_cast<float>(full_popup_h) * open_t);

    const std::int32_t max_scroll =
        std::max<std::int32_t>(0, static_cast<std::int32_t>(items_.size()) - static_cast<std::int32_t>(vis_count));
    scroll_offset_ = std::clamp(scroll_offset_, 0, max_scroll);

    if (open_ && input.is_key_pressed(kButtonMouseLeft) &&
        !input.is_mouse_in_rect({popup_box_.x, popup_box_.y},
                                {popup_box_.w, popup_box_.h + full_popup_h})) {
        open_ = false;
        return;
    }

    if (open_ && max_scroll > 0 && input.wheel_delta() != 0.0f &&
        input.is_mouse_in_rect({popup_box_.x, popup_box_.y + popup_box_.h},
                               {popup_box_.w, full_popup_h})) {
        const std::int32_t step = (input.wheel_delta() > 0.0f) ? 1 : -1;
        scroll_offset_ = std::clamp(scroll_offset_ - step, 0, max_scroll);
    }

    // Unified expanding frame from closed box top down to anim_popup_h (0x4044D220:173..184)
    const Point2i exp_size{popup_box_.w, popup_box_.h + anim_popup_h};
    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu), hover_t);
    dl.add_filled_rounded_rect({popup_box_.x, popup_box_.y}, exp_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({popup_box_.x + 1, popup_box_.y + 1},
                               {exp_size.x - 2, exp_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);

    // Re-draw header selection text & 5/3/1 triangle chevron cleanly inside top section
    dl.add_text({popup_box_.x + 6, popup_box_.y + popup_box_.h / 2},
                render::Color4u8::from_abgr(0xFF7F7F7Fu), items_[selected_],
                render::TextAlign::center_y);
    const auto chev_col = open_ ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                                     render::Color4u8::from_abgr(0xFFBEBEBEu),
                                                     hover_t);
    const std::int32_t cx = popup_box_.x + popup_box_.w;
    const std::int32_t cy = popup_box_.y + popup_box_.h / 2;
    if (open_) {
        dl.add_filled_rect({cx - 12, cy + 1}, {5, 1}, chev_col);
        dl.add_filled_rect({cx - 11, cy}, {3, 1}, chev_col);
        dl.add_filled_rect({cx - 10, cy - 1}, {1, 1}, chev_col);
    } else {
        dl.add_filled_rect({cx - 12, cy - 1}, {5, 1}, chev_col);
        dl.add_filled_rect({cx - 11, cy}, {3, 1}, chev_col);
        dl.add_filled_rect({cx - 10, cy + 1}, {1, 1}, chev_col);
    }

    // Center-widening 1px separator at popup_box bottom edge
    const std::int32_t sep_w = static_cast<std::int32_t>(static_cast<float>(popup_box_.w) * open_t);
    const std::int32_t sep_x =
        popup_box_.x + static_cast<std::int32_t>(static_cast<float>(popup_box_.w) * 0.5f * (1.0f - open_t));
    const auto sep_col = render::color_lerp(render::Color4u8::from_abgr(0xFF2D2D2Du),
                                            render::Color4u8::from_abgr(0xFF3C3C3Cu), open_t);
    dl.add_filled_rect({sep_x, popup_box_.y + popup_box_.h - 1}, {sep_w, 1}, sep_col);

    if (anim_popup_h <= 0) {
        return;
    }

    dl.push_clip_rect({popup_box_.x, popup_box_.y + popup_box_.h}, {popup_box_.w, anim_popup_h}, true);

    if (max_scroll > 0 && full_popup_h > 12) {
        const std::int32_t track_h = full_popup_h - 12;
        const std::int32_t track_x = popup_box_.x + popup_box_.w - 8;
        const std::int32_t track_y = popup_box_.y + popup_box_.h + 6;
        const float thumb_h =
            (static_cast<float>(vis_count) / static_cast<float>(items_.size())) *
            static_cast<float>(track_h);
        const float thumb_y =
            ((static_cast<float>(track_h) - thumb_h) / static_cast<float>(max_scroll)) *
            static_cast<float>(scroll_offset_);
        dl.add_filled_rounded_rect({track_x, track_y}, {2, track_h},
                                   render::Color4u8::from_abgr(0xFF222222u), 2.0f);
        dl.add_filled_rounded_rect({track_x, track_y + static_cast<std::int32_t>(thumb_y)},
                                   {2, static_cast<std::int32_t>(thumb_h + 1.0f)},
                                   render::Color4u8{kAccent.r, kAccent.g, kAccent.b, 220}, 2.0f);
    }

    const std::size_t end_idx = std::min(items_.size(), static_cast<std::size_t>(scroll_offset_) + vis_count);
    std::int32_t ry = popup_box_.y + popup_box_.h + 4;
    for (std::size_t i = static_cast<std::size_t>(scroll_offset_); i < end_idx; ++i) {
        const bool item_hov =
            open_ && input.is_mouse_in_rect({popup_box_.x + 6, ry - 2}, {popup_box_.w - 12, kItemH});
        if (item_hov) {
            input.set_cursor(CursorType::hand);
            if (open_alpha_ >= 1.0f && input.is_key_pressed(kButtonMouseLeft)) {
                selected_ = i;
                open_ = false;
            }
        }
        const auto col = (i == selected_)
                             ? kAccent
                             : (item_hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                         : render::Color4u8::from_abgr(0xFF7F7F7Fu));
        dl.add_text({popup_box_.x + 6, ry + (kItemH - 4) / 2}, col, items_[i],
                    render::TextAlign::center_y);
        ry += kItemH;
    }

    dl.pop_clip_rect();
}

Button::Button(std::string label, Callback on_click, bool require_confirm) noexcept
    : label_(std::move(label)), on_click_(std::move(on_click)),
      require_confirm_(require_confirm) {}

void Button::reset_focus(bool recursive) noexcept {
    confirming_ = false;
    confirm_alpha_ = 0.0f;
    Element::reset_focus(recursive);
}

std::int32_t Button::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                          const InputState& input, float delta_time) {
    constexpr std::int32_t kBtnH = 22;
    bounds_ = {pos.x, pos.y, width, kBtnH};

    if (confirming_) {
        confirm_alpha_ = std::clamp(confirm_alpha_ + delta_time * 4.0f, 0.0f, 1.0f);
        const float conf_t = ease_inout_sine(confirm_alpha_);
        dl.add_text({pos.x + 1, pos.y + kBtnH / 2 + 1},
                    render::Color4u8::from_abgr(0xFFC8C8C8u), "Are you sure?",
                    render::TextAlign::center_y);
        const std::int32_t msg_w = dl.calc_text_size("Are you sure?").x;
        const std::int32_t split_w = std::max(2, width - msg_w - 7);
        const std::int32_t split_x = pos.x + width - split_w;
        const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF2D2D2Du),
                                                   render::Color4u8::from_abgr(0xFF3C3C3Cu),
                                                   conf_t);
        dl.add_filled_rounded_rect({split_x, pos.y}, {split_w, kBtnH}, border_col, 2.0f);
        dl.add_filled_rounded_rect({split_x + 1, pos.y + 1}, {split_w - 2, kBtnH - 2},
                                   render::Color4u8::from_abgr(0xFF1C1C1Cu), 2.0f);
        const std::int32_t half_w = split_w / 2;
        const bool yes_hov = input.is_mouse_in_rect({split_x, pos.y}, {half_w, kBtnH});
        const bool no_hov = input.is_mouse_in_rect({split_x + half_w, pos.y}, {split_w - half_w, kBtnH});
        if (yes_hov || no_hov) {
            input.set_cursor(CursorType::hand);
        }
        dl.add_text({split_x + half_w / 2, pos.y + kBtnH / 2 + 1},
                    yes_hov ? kAccent : render::Color4u8::from_abgr(0xFFC8C8C8u), "Yes",
                    render::TextAlign::center);
        dl.add_text({split_x + half_w + (split_w - half_w) / 2, pos.y + kBtnH / 2 + 1},
                    no_hov ? kAccent : render::Color4u8::from_abgr(0xFFC8C8C8u), "No",
                    render::TextAlign::center);
        dl.add_line({split_x + half_w, pos.y}, {split_x + half_w, pos.y + kBtnH}, border_col,
                    1.0f);

        if (input.is_key_pressed(kButtonMouseRight)) {
            confirming_ = false;
            input.set_active_popup(nullptr);
        } else if (input.is_key_pressed(kButtonMouseLeft)) {
            if (yes_hov && on_click_) {
                on_click_();
            }
            if (yes_hov || no_hov || !input.is_mouse_in_rect(pos, {width, kBtnH})) {
                confirming_ = false;
                input.set_active_popup(nullptr);
            }
        }
        if (confirming_) {
            input.set_active_popup(this);
        }
        return kBtnH + 8;
    }

    const bool can_interact = input.input_allowed() && !input.active_popup();
    const bool hovered = input.is_mouse_in_rect(pos, {width, kBtnH});
    if (hovered && can_interact) {
        input.set_cursor(CursorType::hand);
    }
    const bool held = hovered && can_interact && input.is_key_down(kButtonMouseLeft);
    if (hovered && can_interact && input.is_key_pressed(kButtonMouseLeft)) {
        if (require_confirm_) {
            confirming_ = true;
            confirm_alpha_ = 0.0f;
            input.set_active_popup(this);
        } else if (on_click_) {
            on_click_();
        }
    }

    const float h_step = (hovered && can_interact) ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + h_step, 0.0f, 1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    // Exact colors from sub_40433B30:
    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu),
                                               hover_t);
    dl.add_filled_rounded_rect(pos, {width, kBtnH}, border_col, 2.0f);
    dl.add_filled_rounded_rect({pos.x + 1, pos.y + 1}, {width - 2, kBtnH - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);

    const auto text_col = held ? kAccent
                               : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                                    render::Color4u8::from_abgr(0xFFBEBEBEu),
                                                    hover_t);
    dl.add_text({pos.x + width / 2, pos.y + kBtnH / 2}, text_col, display_label(),
                render::TextAlign::center);

    return kBtnH + 8;
}

ButtonRow::ButtonRow(std::string label, std::vector<std::string> items,
                     std::size_t default_idx) noexcept
    : label_(std::move(label)), items_(std::move(items)),
      selected_(items_.empty() ? 0 : std::min(default_idx, items_.size() - 1)),
      item_hover_alphas_(items_.size(), 0.0f) {}

void ButtonRow::set_selected_index(std::size_t idx) noexcept {
    if (!items_.empty()) {
        selected_ = std::min(idx, items_.size() - 1);
    }
}

std::int32_t ButtonRow::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                             const InputState& input, float delta_time) {
    constexpr std::int32_t kBtnH = 24;
    bounds_ = {pos.x, pos.y, width, kBtnH};
    if (item_hover_alphas_.size() != items_.size()) {
        item_hover_alphas_.assign(items_.size(), 0.0f);
    }

    // Seamless full strip + bottom border (sub_40434770)
    dl.add_filled_rect(pos, {width, kBtnH}, render::Color4u8::from_abgr(0xFF1D1D1Du));
    dl.add_filled_rect({pos.x, pos.y + kBtnH - 1}, {width, 1},
                       render::Color4u8::from_abgr(0xFF292929u));

    if (!items_.empty()) {
        const auto count = static_cast<std::int32_t>(items_.size());
        const std::int32_t base_w = std::max(16, width / count);
        const bool can_interact = input.input_allowed() && !input.active_popup();

        std::int32_t x = pos.x;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            const std::int32_t w = (i + 1 == items_.size()) ? (pos.x + width - x) : base_w;
            const bool hovered = input.is_mouse_in_rect({x, pos.y}, {w, kBtnH});
            if (hovered && can_interact) {
                input.set_cursor(CursorType::hand);
                if (input.is_key_pressed(kButtonMouseLeft)) {
                    selected_ = i;
                }
            }
            const bool active = (i == selected_);
            const float h_step =
                (hovered && can_interact) ? (delta_time * 4.0f) : -(delta_time * 4.0f);
            item_hover_alphas_[i] = std::clamp(item_hover_alphas_[i] + h_step, 0.0f, 1.0f);
            const float h_t = ease_inout_sine(item_hover_alphas_[i]);

            if (h_t > 0.0f) {
                dl.add_filled_rect(
                    {x, pos.y}, {w, kBtnH - 1},
                    render::Color4u8{26, 26, 26, static_cast<std::uint8_t>(h_t * 255.0f)});
            }
            if (i + 1 < items_.size()) {
                dl.add_filled_rect({x + w - 1, pos.y}, {1, kBtnH - 1},
                                   render::Color4u8::from_abgr(0xFF292929u));
            }
            const auto text_col =
                active ? kAccent
                       : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                            render::Color4u8::from_abgr(0xFFBEBEBEu), h_t);
            dl.add_text({x + w / 2, pos.y + kBtnH / 2}, text_col, items_[i],
                        render::TextAlign::center);
            x += w;
        }
    }

    return kBtnH + 8;
}

Listbox::Listbox(std::string label, std::vector<std::string> items, std::size_t default_idx,
                 std::int32_t visible_rows) noexcept
    : label_(std::move(label)), items_(std::move(items)),
      selected_(items_.empty() ? 0 : std::min(default_idx, items_.size() - 1)),
      visible_rows_(std::max<std::int32_t>(3, visible_rows)) {}

void Listbox::set_selected_index(std::size_t idx) noexcept {
    if (!items_.empty()) {
        selected_ = std::min(idx, items_.size() - 1);
    }
}

void Listbox::set_items(std::vector<std::string> items) noexcept {
    items_ = std::move(items);
    if (items_.empty()) {
        selected_ = 0;
        scroll_offset_ = 0;
    } else {
        selected_ = std::min(selected_, items_.size() - 1);
        const std::int32_t max_off =
            std::max<std::int32_t>(0, static_cast<std::int32_t>(items_.size()) - visible_rows_);
        scroll_offset_ = std::clamp(scroll_offset_, 0, max_off);
    }
}

std::int32_t Listbox::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                           const InputState& input, float delta_time) {
    constexpr std::int32_t kLabelH = 16;
    constexpr std::int32_t kRowH = 18;

    std::int32_t cur_y = pos.y;
    const std::string_view disp = display_label();
    if (!disp.empty()) {
        dl.add_text({pos.x + 1, cur_y + kLabelH / 2}, render::Color4u8::from_abgr(0xFFD2D2D2u),
                    disp, render::TextAlign::center_y);
        const std::int32_t lw = dl.calc_text_size(disp).x;
        draw_badges({pos.x + 1 + lw, cur_y + kLabelH / 2}, kLabelH, dl, input, delta_time);
        cur_y += kLabelH + 1;
    }

    const std::int32_t box_h = visible_rows_ * kRowH + 4;
    const Point2i box_pos{pos.x, cur_y};
    const Point2i box_size{width, box_h};
    bounds_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};

    const bool can_interact = input.input_allowed() && !input.active_popup();
    const bool hovered = input.is_mouse_in_rect(box_pos, box_size);
    const std::int32_t max_off =
        std::max<std::int32_t>(0, static_cast<std::int32_t>(items_.size()) - visible_rows_);
    if (hovered && can_interact && max_off > 0 && input.wheel_delta() != 0.0f) {
        const std::int32_t step = (input.wheel_delta() > 0.0f) ? 1 : -1;
        scroll_offset_ = std::clamp(scroll_offset_ - step, 0, max_off);
    } else {
        scroll_offset_ = std::clamp(scroll_offset_, 0, max_off);
    }

    const float h_step = (hovered && can_interact) ? (delta_time * 6.0f) : -(delta_time * 6.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + h_step, 0.0f, 1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu), hover_t);
    dl.add_filled_rounded_rect(box_pos, box_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({box_pos.x + 1, box_pos.y + 1}, {box_size.x - 2, box_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);

    const std::int32_t clip_w = std::max(1, box_size.x - 16);
    std::int32_t max_overflow = 0;
    const std::size_t start_idx = static_cast<std::size_t>(std::max<std::int32_t>(0, scroll_offset_));
    const std::size_t end_idx =
        std::min(items_.size(), start_idx + static_cast<std::size_t>(visible_rows_));
    for (std::size_t i = start_idx; i < end_idx; ++i) {
        const std::int32_t tw = dl.calc_text_size(items_[i]).x;
        max_overflow = std::max(max_overflow, (box_pos.x + 6 + tw) - (box_pos.x + box_size.x - 14) + 6);
    }
    if (hovered && can_interact && max_overflow > 0) {
        marquee_phase_ += static_cast<float>(max_overflow) * 0.5f * delta_time;
        if (marquee_phase_ >= static_cast<float>(max_overflow) * 1.5f) {
            marquee_phase_ = -static_cast<float>(max_overflow);
        }
    } else {
        marquee_phase_ = 0.0f;
    }

    dl.push_clip_rect({box_pos.x + 6, box_pos.y}, {clip_w, box_size.y}, true);
    std::int32_t row_y = box_pos.y + 3;
    for (std::size_t i = start_idx; i < end_idx; ++i) {
        const bool row_hov =
            can_interact && input.is_mouse_in_rect({box_pos.x + 6, row_y - 2}, {box_size.x - 16, kRowH});
        if (row_hov) {
            input.set_cursor(CursorType::hand);
            if (input.is_key_pressed(kButtonMouseLeft)) {
                selected_ = i;
            }
        }
        const bool active = (i == selected_);
        const auto text_col =
            active ? kAccent
                   : (row_hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                              : render::Color4u8::from_abgr(0xFF7F7F7Fu));
        const std::int32_t tw = dl.calc_text_size(items_[i]).x;
        const std::int32_t overflow = std::max(0, (box_pos.x + 6 + tw) - (box_pos.x + box_size.x - 14) + 6);
        const std::int32_t scroll_x =
            (overflow > 0) ? std::clamp(static_cast<std::int32_t>(marquee_phase_), 0, overflow) : 0;

        dl.add_text({box_pos.x + 6 - scroll_x, row_y + (kRowH - 4) / 2}, text_col, items_[i],
                    render::TextAlign::center_y);
        if (scroll_x > 0) {
            dl.add_gradient_rect({box_pos.x + 6, row_y - 1}, {std::min(5, scroll_x), kRowH - 1},
                                 render::Color4u8::from_abgr(0xFF1D1D1Du),
                                 render::Color4u8{29, 29, 29, 100}, true);
        }
        if (overflow > scroll_x) {
            dl.add_gradient_rect({box_pos.x + box_size.x - 15, row_y - 1}, {5, kRowH - 1},
                                 render::Color4u8{29, 29, 29, 100},
                                 render::Color4u8::from_abgr(0xFF1D1D1Du), true);
        }
        row_y += kRowH;
    }
    dl.pop_clip_rect();

    if (max_off > 0 && box_size.y > 12) {
        const std::int32_t track_h = box_size.y - 12;
        const std::int32_t track_x = box_pos.x + box_size.x - 8;
        const std::int32_t track_y = box_pos.y + 6;
        const float thumb_h =
            (static_cast<float>(visible_rows_) / static_cast<float>(items_.size())) *
            static_cast<float>(track_h);
        const float thumb_y =
            ((static_cast<float>(track_h) - thumb_h) / static_cast<float>(max_off)) *
            static_cast<float>(scroll_offset_);
        dl.add_filled_rect({track_x, track_y}, {2, track_h},
                           render::Color4u8::from_abgr(0xFF242424u));
        dl.add_filled_rect({track_x, track_y + static_cast<std::int32_t>(thumb_y)},
                           {2, static_cast<std::int32_t>(thumb_h + 1.0f)}, kAccent);
    }

    return (cur_y - pos.y) + box_h + 8;
}

} // namespace primordial::ui
