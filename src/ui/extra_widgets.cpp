#include "primordial/ui/extra_widgets.hpp"
#include "primordial/render/draw_list.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace primordial::ui {

namespace {

constexpr std::int32_t kButtonEscape = 70;
constexpr std::int32_t kButtonMouseLeft = 107;
constexpr std::int32_t kButtonMouseRight = 108;

#define kAccent (primordial::ui::accent_color())
constexpr render::Color4u8 kBgIdle = render::Color4u8::from_abgr(0xFF292929u);
constexpr render::Color4u8 kBgHover = render::Color4u8::from_abgr(0xFF3C3C3Cu);
constexpr render::Color4u8 kBgInner = render::Color4u8::from_abgr(0xFF1D1D1Du);
constexpr render::Color4u8 kSeparator = render::Color4u8::from_abgr(0xFF2D2D2Du);
constexpr render::Color4u8 kTextBright = render::Color4u8::from_abgr(0xFFBEBEBEu);
constexpr render::Color4u8 kTextMuted = render::Color4u8::from_abgr(0xFF7F7F7Fu);
constexpr render::Color4u8 kTextLabel = render::Color4u8::from_abgr(0xFFD2D2D2u);

// Popup list names from c_keybind::draw (0x40445835..0x40445988).
constexpr std::array<std::string_view, 5> kModeNames = {
    "Toggle",
    "Hold On",
    "Hold Off",
    "On",
    "Off",
};

// Closed badge prefixes from c_keybind::format_badge_text (0x40446850..0x40446D88).
constexpr std::array<std::string_view, 5> kBadgeModeStrings = {
    "Toggle: ",
    "Hold On: ",
    "Hold Off: ",
    "Always On",
    "Always Off",
};

// Source Engine ButtonCode_t names for indices [0, 113].
constexpr std::array<std::string_view, InputState::kMaxButtons> kButtonNames = {
    "None",       "0",          "1",          "2",          "3",          "4",
    "5",          "6",          "7",          "8",          "9",          "A",
    "B",          "C",          "D",          "E",          "F",          "G",
    "H",          "I",          "J",          "K",          "L",          "M",
    "N",          "O",          "P",          "Q",          "R",          "S",
    "T",          "U",          "V",          "W",          "X",          "Y",
    "Z",          "Pad 0",      "Pad 1",      "Pad 2",      "Pad 3",      "Pad 4",
    "Pad 5",      "Pad 6",      "Pad 7",      "Pad 8",      "Pad 9",      "Pad /",
    "Pad *",      "Pad -",      "Pad +",      "Pad Enter",  "Pad .",      "[",
    "]",          ";",          "'",          "`",          ",",          ".",
    "/",          "\\",         "-",          "=",          "Enter",      "Space",
    "Backspace",  "Tab",        "Caps Lock",  "Num Lock",   "Escape",     "Scroll Lock",
    "Insert",     "Delete",     "Home",       "End",        "Page Up",    "Page Down",
    "Break",      "LAlt",       "RAlt",       "LCtrl",      "RCtrl",      "LShift",
    "RShift",     "LWin",       "RWin",       "App",        "Up",         "Left",
    "Down",       "Right",      "F1",         "F2",         "F3",         "F4",
    "F5",         "F6",         "F7",         "F8",         "F9",         "F10",
    "F11",        "F12",        "Caps Toggle","Num Toggle", "Scr Toggle", "Mouse1",
    "Mouse2",     "Mouse3",     "Mouse4",     "Mouse5",     "Wheel Up",   "Wheel Down",
};

std::string_view button_code_to_name(std::int32_t code) noexcept {
    if (code <= 0 || static_cast<std::size_t>(code) >= kButtonNames.size()) {
        return "None";
    }
    return kButtonNames[static_cast<std::size_t>(code)];
}

std::string build_multicombo_summary(const std::vector<MultiCombo::Item>& items,
                                     const render::DrawListWrapper& dl,
                                     std::int32_t max_text_w) {
    std::string summary;
    for (const auto& [name, selected] : items) {
        if (!selected) {
            continue;
        }
        std::string candidate = summary.empty() ? name : (summary + ", " + name);
        if (dl.calc_text_size(candidate).x <= max_text_w) {
            summary = std::move(candidate);
            continue;
        }

        if (summary.empty()) {
            // Single selected item already exceeds max_text_w: fit prefix + "...".
            std::string clipped = name;
            while (!clipped.empty() && dl.calc_text_size(clipped + "...").x > max_text_w) {
                clipped.pop_back();
            }
            summary = clipped.empty() ? std::string("...") : (clipped + "...");
        } else {
            // Trim prior entries if needed so "<summary>..." fits within max_text_w.
            while (!summary.empty() && dl.calc_text_size(summary + "...").x > max_text_w) {
                const auto sep = summary.rfind(", ");
                if (sep == std::string::npos) {
                    summary.clear();
                    break;
                }
                summary.erase(sep);
            }
            summary = summary.empty() ? std::string("...") : (summary + "...");
        }
        break;
    }

    if (summary.empty()) {
        return "-";
    }
    return summary;
}

} // namespace

Keybind::Keybind(std::string label, std::int32_t default_key, KeybindMode default_mode,
                 bool key_only, bool limit_modes) noexcept
    : label_(std::move(label)),
      key_(std::clamp(default_key, 0, static_cast<std::int32_t>(InputState::kMaxButtons - 1))),
      mode_(key_only ? KeybindMode::toggle : default_mode),
      key_only_(key_only),
      limit_modes_(limit_modes) {}

std::string_view Keybind::key_name() const noexcept {
    return button_code_to_name(key_);
}

void Keybind::set_key(std::int32_t button_code) noexcept {
    key_ = std::clamp(button_code, 0, static_cast<std::int32_t>(InputState::kMaxButtons - 1));
}

void Keybind::set_mode(KeybindMode mode) noexcept {
    const auto clamped = std::clamp(static_cast<std::int32_t>(mode), 0, 4);
    mode_ = key_only_ ? KeybindMode::toggle : static_cast<KeybindMode>(clamped);
}

bool Keybind::is_active(const InputState& input) const noexcept {
    if (key_only_) {
        return key_ != 0 && input.is_key_down(key_);
    }

    switch (mode_) {
    case KeybindMode::toggle:
        return key_ != 0 && toggled_;
    case KeybindMode::hold_on:
        return key_ != 0 && input.is_key_down(key_);
    case KeybindMode::hold_off:
        return key_ != 0 && !input.is_key_down(key_);
    case KeybindMode::always_on:
        return true;
    case KeybindMode::off:
    default:
        return false;
    }
}

void Keybind::poll_toggle(const InputState& input) noexcept {
    if (!listening_ && !popup_open_ && !key_only_ && mode_ == KeybindMode::toggle && key_ != 0 &&
        input.is_key_pressed(key_)) {
        toggled_ = !toggled_;
    }
}

void Keybind::reset_focus(bool recursive) noexcept {
    listening_ = false;
    popup_open_ = false;
    open_alpha_ = 0.0f;
    sep_alpha_ = 0.0f;
    Element::reset_focus(recursive);
}

std::string Keybind::format_badge_text() const {
    const std::string_view suffix = listening_ ? std::string_view("...") : button_code_to_name(key_);
    if (key_only_) {
        return std::string("Key: ") + std::string(suffix);
    }
    if (mode_ == KeybindMode::always_on) {
        return "Always On";
    }
    if (mode_ == KeybindMode::off) {
        return "Always Off";
    }
    const auto mode_idx = static_cast<std::size_t>(mode_);
    if (mode_idx < kBadgeModeStrings.size()) {
        return std::string(kBadgeModeStrings[mode_idx]) + std::string(suffix);
    }
    return std::string(suffix);
}

std::int32_t Keybind::compute_badge_width(const render::DrawListWrapper& dl,
                                          std::int32_t max_w,
                                          std::int32_t min_w,
                                          std::string_view badge_text) const noexcept {
    // 0x40446850 + 0x40446050: calc_text_size_small(text).x + 10, floored by (int)(row_h * 1.75f).
    const std::int32_t text_w = dl.calc_text_size_small(badge_text).x + 10;
    return std::min(max_w, std::max(min_w, text_w));
}

Point2i Keybind::inline_size(const render::DrawListWrapper& dl) const noexcept {
    constexpr std::int32_t kRowH = 14;
    const std::int32_t min_w = static_cast<std::int32_t>(static_cast<float>(kRowH) * 1.75f);
    const std::string badge_text = format_badge_text();
    return {compute_badge_width(dl, 180, min_w, badge_text), kRowH};
}

void Keybind::draw_inline(Point2i pos, std::int32_t row_h, const render::DrawListWrapper& dl,
                          const InputState& input, float delta_time) {
    constexpr std::int32_t kRowH = 14;
    const std::int32_t min_w = static_cast<std::int32_t>(static_cast<float>(row_h) * 1.75f);
    const std::string badge_text = format_badge_text();
    const std::int32_t badge_w = compute_badge_width(dl, 180, min_w, badge_text);
    const Point2i badge_pos{pos.x, pos.y + (row_h - kRowH) / 2};
    draw_badge(badge_pos, badge_w, kRowH, badge_text, dl, input, delta_time);
}

std::int32_t Keybind::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                           const InputState& input, float delta_time) {
    constexpr std::int32_t kRowH = 14;
    const std::int32_t min_w = static_cast<std::int32_t>(static_cast<float>(kRowH) * 1.75f);
    const std::string badge_text = format_badge_text();
    const std::int32_t badge_w = compute_badge_width(dl, width, min_w, badge_text);
    const Point2i badge_pos{pos.x + width - badge_w, pos.y};

    draw_badge(badge_pos, badge_w, kRowH, badge_text, dl, input, delta_time);

    const std::string_view disp = display_label();
    if (!disp.empty()) {
        const bool hovered_lbl =
            input.is_mouse_in_rect(pos, {std::max(1, width - badge_w - 4), kRowH});
        const auto label_col =
            is_off_mode() ? kTextMuted
                          : (is_active(input)
                                 ? kTextLabel
                                 : render::color_lerp(kTextBright, kTextLabel,
                                                      hovered_lbl ? 1.0f : hover_alpha_));
        dl.add_text({pos.x, pos.y + kRowH / 2}, label_col, disp, render::TextAlign::center_y);
        const std::int32_t label_w = dl.calc_text_size(disp).x;
        draw_badges({pos.x + label_w, pos.y + kRowH / 2}, kRowH, dl, input, delta_time);
    }

    return kRowH + 7;
}

void Keybind::draw_badge(Point2i badge_pos, std::int32_t badge_w, std::int32_t row_h,
                         std::string_view badge_text, const render::DrawListWrapper& dl,
                         const InputState& input, float delta_time) {
    small_font_h_ = std::max(1, dl.calc_text_size_small("Always").y);
    const std::int32_t visible_modes = limit_modes_ ? 3 : 5;
    popup_h_ = visible_modes * (small_font_h_ + 1) + 6;

    bounds_ = {badge_pos.x, badge_pos.y, badge_w, row_h};
    badge_rect_ = {badge_pos.x, badge_pos.y, badge_w, row_h};

    if (!input.input_allowed()) {
        hover_alpha_ = 0.0f;
        open_alpha_ = 0.0f;
        sep_alpha_ = 0.0f;
        popup_open_ = false;
        listening_ = false;
    }

    const bool hovered = input.is_mouse_in_rect(badge_pos, {badge_w, row_h});
    const bool can_interact =
        input.input_allowed() && (!input.active_popup() || input.active_popup() == this);

    if (can_interact) {
        if (!popup_open_ && open_alpha_ <= 0.0f) {
            if (listening_) {
                input.set_capturing_keyboard(true);
                for (std::int32_t code = 1;
                     code < static_cast<std::int32_t>(InputState::kMaxButtons); ++code) {
                    if (input.is_key_pressed(code)) {
                        key_ = (code == kButtonEscape) ? 0 : code;
                        listening_ = false;
                        break;
                    }
                }
            } else {
                if (hovered) {
                    if (!key_only_) {
                        input.set_cursor(CursorType::hand);
                    }
                    const bool bindable = key_only_ || (mode_ != KeybindMode::always_on &&
                                                        mode_ != KeybindMode::off);
                    if (bindable && input.is_key_pressed(kButtonMouseLeft)) {
                        listening_ = true;
                    } else if (!key_only_ && input.is_key_pressed(kButtonMouseRight)) {
                        popup_open_ = true;
                        input.set_active_popup(this);
                    }
                }
            }
        }
    }

    if (input.input_allowed()) {
        const float hover_step =
            ((hovered && can_interact) || listening_ || popup_open_) ? (delta_time * 4.0f)
                                                                     : -(delta_time * 4.0f);
        hover_alpha_ = std::clamp(hover_alpha_ + hover_step, 0.0f, 1.0f);

        const float open_step = popup_open_ ? (delta_time * 4.0f) : -(delta_time * 4.0f);
        open_alpha_ = std::clamp(open_alpha_ + open_step, 0.0f, 1.0f);

        const float sep_step = popup_open_ ? (delta_time * 3.0f) : -(delta_time * 3.0f);
        sep_alpha_ = std::clamp(sep_alpha_ + sep_step, 0.0f, 1.0f);
    }

    // Closed state draws inline; open/closing draws full expanded box once in draw_overlay().
    if (open_alpha_ <= 0.0f) {
        const float hover_t = ease_inout_sine(hover_alpha_);
        const auto bg_col = render::color_lerp(kBgIdle, kBgHover, hover_t);
        dl.add_filled_rounded_rect(badge_pos, {badge_w, row_h}, bg_col, 2.0f);
        dl.add_filled_rounded_rect({badge_pos.x + 1, badge_pos.y + 1}, {badge_w - 2, row_h - 2},
                                   kBgInner, 2.0f);
        const std::int32_t text_y = badge_pos.y + row_h / 2 - 1;
        dl.add_text_small({badge_pos.x + 5, text_y}, kTextMuted, badge_text,
                          render::TextAlign::center_y);
    }

    if (popup_open_ || open_alpha_ > 0.0f || listening_) {
        input.set_active_popup(this);
    } else if (input.active_popup() == this) {
        input.set_active_popup(nullptr);
    }
}

void Keybind::draw_overlay(const render::DrawListWrapper& dl, const InputState& input) {
    if (!popup_open_ && open_alpha_ <= 0.0f) {
        if (!listening_ && input.active_popup() == this) {
            input.set_active_popup(nullptr);
        }
        return;
    }

    const Point2i badge_pos{badge_rect_.x, badge_rect_.y};
    const std::int32_t badge_w = badge_rect_.w;
    const std::int32_t row_h = badge_rect_.h;
    const std::int32_t item_h = std::max(1, small_font_h_);
    const std::int32_t step_y = item_h + 1;

    const float open_t = ease_inout_sine(open_alpha_);
    const float hover_t = ease_inout_sine(hover_alpha_);
    const float sep_t = ease_inout_sine(sep_alpha_);
    const std::int32_t anim_h = static_cast<std::int32_t>(static_cast<float>(popup_h_) * open_t);

    if (popup_open_) {
        if (open_alpha_ >= 1.0f && input.is_key_pressed(kButtonMouseLeft)) {
            std::int32_t item_y = badge_pos.y + row_h + 1;
            for (std::int32_t i = 0; i < 5; ++i) {
                if (limit_modes_ && (i == 2 || i == 3)) {
                    continue;
                }
                if (input.is_mouse_in_rect({badge_pos.x, item_y}, {badge_w, step_y})) {
                    mode_ = static_cast<KeybindMode>(i);
                    break;
                }
                item_y += step_y;
            }
            popup_open_ = false;
        } else if (input.is_key_pressed(kButtonMouseLeft) || input.is_key_pressed(kButtonEscape)) {
            popup_open_ = false;
        }
    }

    const Point2i exp_size{badge_w, row_h + anim_h};
    const auto border_col = render::color_lerp(kBgIdle, kBgHover, hover_t);
    dl.add_filled_rounded_rect(badge_pos, exp_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({badge_pos.x + 1, badge_pos.y + 1},
                               {exp_size.x - 2, exp_size.y - 2}, kBgInner, 2.0f);

    // Center-widening 1px divider driven by sep_alpha_ (0x40445612..0x40445705).
    const std::int32_t inner_w = std::max(0, badge_w - 2);
    const std::int32_t sep_w = static_cast<std::int32_t>(static_cast<float>(inner_w) * sep_t);
    if (sep_w > 0) {
        const std::int32_t sep_x =
            badge_pos.x + 1 +
            static_cast<std::int32_t>(static_cast<float>(inner_w) * 0.5f -
                                      sep_t * (static_cast<float>(inner_w) * 0.5f));
        const auto sep_col = render::color_lerp(kSeparator, kBgHover, hover_t);
        dl.add_filled_rect({sep_x, badge_pos.y + row_h - 1}, {sep_w, 1}, sep_col);
    }

    if (anim_h > 0) {
        dl.push_clip_rect({badge_pos.x, badge_pos.y + row_h}, {badge_w, anim_h}, true);
        std::int32_t item_y = badge_pos.y + row_h + 1;
        for (std::int32_t i = 0; i < 5; ++i) {
            if (limit_modes_ && (i == 2 || i == 3)) {
                continue;
            }
            const bool selected = (static_cast<std::int32_t>(mode_) == i);
            const bool item_hov =
                popup_open_ && input.is_mouse_in_rect({badge_pos.x, item_y}, {badge_w, step_y});
            if (item_hov) {
                input.set_cursor(CursorType::hand);
            }
            const auto item_col = selected ? kAccent : (item_hov ? kTextBright : kTextMuted);
            const std::int32_t text_y =
                item_y + static_cast<std::int32_t>(static_cast<float>(item_h) * 0.5f) - 1;
            dl.add_text_small({badge_pos.x + 5, text_y}, item_col,
                              kModeNames[static_cast<std::size_t>(i)],
                              render::TextAlign::center_y);
            item_y += step_y;
        }
        dl.pop_clip_rect();
    }

    const std::int32_t header_y = badge_pos.y + row_h / 2 - 1;
    dl.add_text_small({badge_pos.x + 5, header_y}, kTextMuted, format_badge_text(),
                      render::TextAlign::center_y);
}

MultiCombo::MultiCombo(std::string label, std::vector<Item> items) noexcept
    : label_(std::move(label)), items_(std::move(items)) {}

bool MultiCombo::is_selected(std::size_t idx) const noexcept {
    if (idx >= items_.size()) {
        return false;
    }
    return items_[idx].second;
}

void MultiCombo::set_selected(std::size_t idx, bool selected) noexcept {
    if (idx < items_.size()) {
        items_[idx].second = selected;
    }
}

void MultiCombo::reset_focus(bool recursive) noexcept {
    open_ = false;
    open_alpha_ = 0.0f;
    Element::reset_focus(recursive);
}

std::int32_t MultiCombo::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                              const InputState& input, float delta_time) {
    constexpr std::int32_t kLabelH = 16;
    constexpr std::int32_t kBoxH = 20;

    const std::string_view disp = display_label();
    const bool has_label = !disp.empty();
    if (has_label) {
        draw_inline_children(pos, width, kLabelH, dl, input, delta_time);
        dl.add_text({pos.x + 1, pos.y + kLabelH / 2}, kTextLabel, disp,
                    render::TextAlign::center_y);
        const std::int32_t label_w = dl.calc_text_size(disp).x;
        draw_badges({pos.x + 1 + label_w, pos.y}, kLabelH, dl, input, delta_time);
    } else {
        draw_inline_children({pos.x, pos.y}, width, kLabelH, dl, input, delta_time);
    }

    const std::int32_t label_total_h = has_label ? (kLabelH + 1) : 0;
    const Point2i box_pos{pos.x, pos.y + label_total_h};
    const Point2i box_size{width, kBoxH};
    bounds_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};
    popup_box_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};

    const bool can_open =
        input.input_allowed() && (!input.active_popup() || input.active_popup() == this);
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

    if (open_) {
        std::int32_t max_ov = 0;
        for (const auto& [name, sel] : items_) {
            (void)sel;
            max_ov = std::max(max_ov, dl.calc_text_size(name).x - std::max(0, box_size.x - 24) + 6);
        }
        if (max_ov > 0) {
            marquee_phase_ += static_cast<float>(max_ov) * 0.5f * delta_time;
            if (marquee_phase_ >= static_cast<float>(max_ov) * 1.5f) {
                marquee_phase_ = -static_cast<float>(max_ov);
            }
        } else {
            marquee_phase_ = 0.0f;
        }
    } else {
        marquee_phase_ = 0.0f;
    }

    const auto border_col = render::color_lerp(kBgIdle, kBgHover, hover_t);
    dl.add_filled_rounded_rect(box_pos, box_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({box_pos.x + 1, box_pos.y + 1}, {box_size.x - 2, box_size.y - 2},
                               kBgInner, 2.0f);

    const std::int32_t max_text_w = std::max(0, box_size.x - 24);
    const std::string summary = build_multicombo_summary(items_, dl, max_text_w);
    const bool any_selected = std::any_of(items_.begin(), items_.end(),
                                          [](const Item& item) { return item.second; });
    const auto summary_col =
        any_selected ? render::color_lerp(kTextMuted, kTextBright, std::max(0.45f, hover_t))
                     : render::color_lerp(kTextMuted, kTextBright, hover_t);

    dl.push_clip_rect({box_pos.x + 6, box_pos.y}, {max_text_w, kBoxH}, true);
    dl.add_text({box_pos.x + 6, box_pos.y + kBoxH / 2}, summary_col, summary,
                render::TextAlign::center_y);
    dl.pop_clip_rect();

    // 3 horizontal 10x1 bars on right (0x4044D220:360..411)
    const auto bar_col = open_ ? kTextBright : render::color_lerp(kTextMuted, kTextBright, hover_t);
    const std::int32_t icon_x = box_pos.x + box_size.x - 16;
    const std::int32_t mid_y = box_pos.y + kBoxH / 2;
    dl.add_filled_rect({icon_x, mid_y - 4}, {10, 1}, bar_col);
    dl.add_filled_rect({icon_x, mid_y - 1}, {10, 1}, bar_col);
    dl.add_filled_rect({icon_x, mid_y + 2}, {10, 1}, bar_col);

    if (open_ || open_alpha_ > 0.0f) {
        input.set_active_popup(this);
    } else if (input.active_popup() == this) {
        input.set_active_popup(nullptr);
    }

    return label_total_h + kBoxH + 8;
}

void MultiCombo::draw_overlay(const render::DrawListWrapper& dl, const InputState& input) {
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
    const std::int32_t anim_popup_h =
        static_cast<std::int32_t>(static_cast<float>(full_popup_h) * open_t);

    const std::int32_t max_scroll = std::max<std::int32_t>(
        0, static_cast<std::int32_t>(items_.size()) - static_cast<std::int32_t>(vis_count));
    scroll_offset_ = std::clamp(scroll_offset_, 0, max_scroll);

    if (open_ && (input.is_key_pressed(kButtonEscape) ||
                  (input.is_key_pressed(kButtonMouseLeft) &&
                   !input.is_mouse_in_rect({popup_box_.x, popup_box_.y},
                                           {popup_box_.w, popup_box_.h + full_popup_h})))) {
        open_ = false;
        return;
    }

    if (open_ && max_scroll > 0 && input.wheel_delta() != 0.0f &&
        input.is_mouse_in_rect({popup_box_.x, popup_box_.y + popup_box_.h},
                               {popup_box_.w, full_popup_h})) {
        const std::int32_t step = (input.wheel_delta() > 0.0f) ? 1 : -1;
        scroll_offset_ = std::clamp(scroll_offset_ - step, 0, max_scroll);
    }

    const Point2i exp_size{popup_box_.w, popup_box_.h + anim_popup_h};
    const auto border_col = render::color_lerp(kBgIdle, kBgHover, hover_t);
    dl.add_filled_rounded_rect({popup_box_.x, popup_box_.y}, exp_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({popup_box_.x + 1, popup_box_.y + 1},
                               {exp_size.x - 2, exp_size.y - 2}, kBgInner, 2.0f);

    const std::int32_t max_text_w = std::max(0, popup_box_.w - 24);
    const std::string summary = build_multicombo_summary(items_, dl, max_text_w);
    dl.push_clip_rect({popup_box_.x + 6, popup_box_.y}, {max_text_w, popup_box_.h}, true);
    dl.add_text({popup_box_.x + 6, popup_box_.y + popup_box_.h / 2}, kTextMuted, summary,
                render::TextAlign::center_y);
    dl.pop_clip_rect();

    const auto bar_col = open_ ? kTextBright : render::color_lerp(kTextMuted, kTextBright, hover_t);
    const std::int32_t icon_x = popup_box_.x + popup_box_.w - 16;
    const std::int32_t mid_y = popup_box_.y + popup_box_.h / 2;
    dl.add_filled_rect({icon_x, mid_y - 4}, {10, 1}, bar_col);
    dl.add_filled_rect({icon_x, mid_y - 1}, {10, 1}, bar_col);
    dl.add_filled_rect({icon_x, mid_y + 2}, {10, 1}, bar_col);

    const std::int32_t sep_w = static_cast<std::int32_t>(static_cast<float>(popup_box_.w) * open_t);
    const std::int32_t sep_x =
        popup_box_.x + static_cast<std::int32_t>(static_cast<float>(popup_box_.w) * 0.5f * (1.0f - open_t));
    const auto sep_col = render::color_lerp(kBgIdle, kBgHover, open_t);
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

    const std::size_t end_idx =
        std::min(items_.size(), static_cast<std::size_t>(scroll_offset_) + vis_count);
    std::int32_t iy = popup_box_.y + popup_box_.h + 4;
    for (std::size_t i = static_cast<std::size_t>(scroll_offset_); i < end_idx; ++i) {
        const bool item_hov =
            open_ && input.is_mouse_in_rect({popup_box_.x + 6, iy - 2}, {popup_box_.w - 12, kItemH});
        if (item_hov) {
            input.set_cursor(CursorType::hand);
            if (open_alpha_ >= 1.0f && input.is_key_pressed(kButtonMouseLeft)) {
                items_[i].second = !items_[i].second;
            }
        }
        const auto col = items_[i].second ? kAccent : (item_hov ? kTextBright : kTextMuted);
        dl.add_text({popup_box_.x + 6, iy + (kItemH - 4) / 2}, col, items_[i].first,
                    render::TextAlign::center_y);
        iy += kItemH;
    }

    dl.pop_clip_rect();
}

} // namespace primordial::ui
