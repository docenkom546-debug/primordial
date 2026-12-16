#include "primordial/ui/menu_window.hpp"
#include "primordial/render/draw_list.hpp"
#include "primordial/render/menu_logo_rgba.hpp"
#include "primordial/render/weapon_icons_rgba.hpp"
#include "primordial/ui/checkbox.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace primordial::ui {

namespace {
constexpr std::int32_t kButtonMouseLeft = 107;
constexpr std::int32_t kButtonLeftAlt = 79;
#define kAccent (primordial::ui::accent_color())
} // namespace

void MenuTab::add_subtab(MenuSubtab* subtab) {
    if (subtab) {
        subtabs_.push_back(SubtabSlot{subtab, 0.0f, 0.0f, 0, 0});
    }
}

void MenuTab::remove_subtab(MenuSubtab* subtab) {
    if (!subtab) {
        return;
    }
    subtabs_.erase(std::remove_if(subtabs_.begin(), subtabs_.end(),
                                  [subtab](const SubtabSlot& s) { return s.subtab == subtab; }),
                   subtabs_.end());
    if (!subtabs_.empty() && active_subtab_ >= subtabs_.size()) {
        active_subtab_ = 0;
    }
}

void MenuTab::draw(const render::DrawListWrapper& dl, const InputState& input, float delta_time,
                   float wheel_delta, bool fade_active) {
    if (subtabs_.empty()) {
        return;
    }

    const auto count = static_cast<std::int32_t>(subtabs_.size());
    active_subtab_ = static_cast<std::uint32_t>(
        std::clamp(static_cast<std::int32_t>(active_subtab_), 0, count - 1));

    if (!subtabs_[active_subtab_].subtab->is_visible() ||
        !subtabs_[active_subtab_].subtab->is_enabled()) {
        for (std::size_t i = 0; i < subtabs_.size(); ++i) {
            if (subtabs_[i].subtab && subtabs_[i].subtab->is_visible() &&
                subtabs_[i].subtab->is_enabled()) {
                active_subtab_ = static_cast<std::uint32_t>(i);
                break;
            }
        }
    }

    constexpr std::int32_t kItemH = 30;      // 12px glyph cap height * 2.5f (0x4045b37f)
    constexpr std::int32_t kItemStep = kItemH + 6; // 36px step matching 0x4045b83c
    const auto visible_slots =
        std::max<std::int32_t>(1, (rect_.h - 12) / kItemStep);
    std::int32_t visible_count = 0;
    for (const auto& slot : subtabs_) {
        if (slot.subtab && slot.subtab->is_visible() && slot.subtab->is_enabled()) {
            ++visible_count;
        }
    }

    if (visible_count <= 1 || visible_count <= visible_slots) {
        scroll_offset_ = 0;
    } else if (wheel_delta != 0.0f &&
               input.is_mouse_in_rect({rect_.x, rect_.y + 12}, {145, rect_.h - 101})) {
        const std::int32_t step = (wheel_delta > 0.0f) ? 1 : -1;
        scroll_offset_ = std::clamp(scroll_offset_ - step, 0, visible_count - visible_slots);
    } else {
        scroll_offset_ = std::clamp(scroll_offset_, 0, visible_count - visible_slots);
    }

    const std::int32_t sidebar_w =
        (visible_count > 1 || (always_show_sidebar_ && visible_count >= 1)) ? 145 : 0;
    if (sidebar_w > 0) {
        const std::int32_t sb_rect_h = std::max<std::int32_t>(1, rect_.h - 1);
        // Exact sidebar colors & clip rect from sub_4045B160 (0x4045B316 = 0xFF222222):
        dl.add_filled_rect({rect_.x, rect_.y}, {sidebar_w, sb_rect_h},
                           render::Color4u8::from_abgr(0xFF222222u));
        dl.push_clip_rect({rect_.x, rect_.y}, {sidebar_w, sb_rect_h}, true);

        std::int32_t skipped = 0;
        std::int32_t drawn = 0;
        std::int32_t sub_y = rect_.y + 12;

        for (std::size_t i = 0; i < subtabs_.size(); ++i) {
            auto& slot = subtabs_[i];
            if (!slot.subtab->is_visible() || !slot.subtab->is_enabled()) {
                slot.hover_alpha = 0.0f;
                slot.active_alpha = 0.0f;
                continue;
            }

            if (skipped < scroll_offset_) {
                const float val = (active_subtab_ == i) ? 1.0f : 0.0f;
                slot.hover_alpha = val;
                slot.active_alpha = val;
                ++skipped;
                continue;
            }

            if (drawn < visible_slots) {
                ++drawn;
                const bool hovered = input.is_mouse_in_rect({rect_.x, sub_y}, {145, kItemH});
                if (hovered && input.input_allowed() && input.is_key_pressed(kButtonMouseLeft)) {
                    if (active_subtab_ != i) {
                        input.set_active_popup(nullptr);
                        for (auto& s : subtabs_) {
                            s.subtab->on_deactivate();
                        }
                    }
                    active_subtab_ = static_cast<std::uint32_t>(i);
                }
                const float hover_delta =
                    (hovered || active_subtab_ == i) ? (delta_time * 4.0f) : -(delta_time * 4.0f);
                slot.hover_alpha = std::clamp(slot.hover_alpha + hover_delta, 0.0f, 1.0f);

                const float active_delta =
                    (active_subtab_ == i) ? (delta_time * 4.0f) : -(delta_time * 4.0f);
                slot.active_alpha = std::clamp(slot.active_alpha + active_delta, 0.0f, 1.0f);

                const float hover_t = ease_inout_sine(slot.hover_alpha);
                const float active_t = ease_inout_sine(slot.active_alpha);

                // Gradient background + 3px accent bar (alpha 100->255) from sub_4045B160
                if (active_t > 0.0f) {
                    const auto grad_w = 1 + static_cast<std::int32_t>(active_t * 144.0f);
                    dl.add_gradient_rect({rect_.x, sub_y}, {grad_w, kItemH},
                                         render::Color4u8{46, 46, 46, 255},
                                         render::Color4u8{41, 41, 41, 0}, true);
                }
                const auto bar_w = static_cast<std::int32_t>(hover_t * 3.0f);
                if (bar_w > 0) {
                    const auto bar_col = render::color_lerp(
                        render::Color4u8{kAccent.r, kAccent.g, kAccent.b, 100}, kAccent, active_t);
                    dl.add_filled_rect({rect_.x, sub_y}, {bar_w, kItemH}, bar_col);
                }

                const auto txt_col = (active_subtab_ == i)
                                         ? render::Color4u8::from_abgr(0xFFE6E6E6u)
                                         : render::color_lerp(
                                               render::Color4u8::from_abgr(0xFF8C8C8Cu),
                                               render::Color4u8::from_abgr(0xFFC8C8C8u), hover_t);
                dl.add_text_bold({rect_.x + 12, sub_y + kItemH / 2 - 1}, txt_col,
                                 slot.subtab->name(), render::TextAlign::center_y);
                const auto w_icon = slot.subtab->weapon_icon();
                if (w_icon != render::WeaponIconId::none) {
                    const auto text_w = dl.calc_text_size_bold(slot.subtab->name()).x;
                    const auto icon_sz = dl.weapon_icon_size(w_icon);
                    const auto icon_col = render::color_lerp(
                        render::Color4u8::from_abgr(0xFF8C8C8Cu),
                        render::Color4u8::from_abgr(0xFFC8C8C8u), hover_t);
                    dl.add_weapon_icon(
                        {rect_.x + text_w + 18, sub_y + kItemH / 2 - icon_sz.y / 2},
                        icon_col, w_icon);
                }
                sub_y += kItemStep;
            } else {
                const float val = (active_subtab_ == i) ? 1.0f : 0.0f;
                slot.hover_alpha = val;
                slot.active_alpha = val;
            }
        }

        // Exact 1px inner highlight (#292929 @ +143) + 1px divider (#171717 @ +144) from 0x4045B87B
        dl.add_filled_rect({rect_.x + 143, rect_.y}, {1, sb_rect_h},
                           render::Color4u8::from_abgr(0xFF292929u));
        dl.add_filled_rect({rect_.x + 144, rect_.y}, {1, sb_rect_h},
                           render::Color4u8::from_abgr(0xFF171717u));

        // Sidebar 2px scrollbar on hover when subtabs overflow (0x4045B160)
        if (visible_count > visible_slots &&
            input.is_mouse_in_rect({rect_.x, rect_.y}, {sidebar_w, sb_rect_h})) {
            const std::int32_t sb_h = rect_.h - 13;
            if (sb_h > 0) {
                const float thumb_h =
                    (static_cast<float>(visible_slots) / static_cast<float>(visible_count)) *
                    static_cast<float>(sb_h);
                const float step_y =
                    (static_cast<float>(sb_h) - thumb_h) /
                    static_cast<float>(std::max(1, visible_count - visible_slots));
                const std::int32_t thumb_y =
                    rect_.y + 12 +
                    static_cast<std::int32_t>(step_y * static_cast<float>(scroll_offset_));
                dl.add_filled_rect({rect_.x + 143, rect_.y + 12}, {2, sb_h},
                                   render::Color4u8::from_abgr(0xFF202020u));
                dl.add_filled_rect(
                    {rect_.x + 143, thumb_y},
                    {2, std::max<std::int32_t>(4, static_cast<std::int32_t>(thumb_h))}, kAccent);
            }
        }

        dl.pop_clip_rect();
    }

    const Rect2i sub_rect{rect_.x + sidebar_w, rect_.y, rect_.w - sidebar_w, rect_.h};
    subtabs_[active_subtab_].subtab->set_rect(sub_rect);
    subtabs_[active_subtab_].subtab->draw(dl, input, delta_time, wheel_delta, fade_active);
}

void MenuWindow::initialize_centered(std::int32_t screen_w, std::int32_t screen_h) noexcept {
    if (screen_w > 0 && screen_h > 0) {
        pos_.x = static_cast<std::int32_t>(
            std::max(0.0f, static_cast<float>(screen_w) * 0.5f - static_cast<float>(size_.x) * 0.5f));
        pos_.y = static_cast<std::int32_t>(
            std::max(0.0f, static_cast<float>(screen_h) * 0.5f - static_cast<float>(size_.y) * 0.5f));
        is_open_ = true;
        open_alpha_ = 1.0f;
    }
    initialized_ = true;
}

void MenuWindow::apply_layout_bounds(Point2i new_pos, Point2i new_size, std::int32_t screen_w,
                                     std::int32_t screen_h) noexcept {
    if (screen_w > 0 && screen_h > 0) {
        const std::int32_t max_w = std::max(min_size_.x, screen_w - 32);
        const std::int32_t max_h = std::max(min_size_.y, screen_h - 32);
        size_.x = std::clamp(new_size.x, min_size_.x, max_w);
        size_.y = std::clamp(new_size.y, min_size_.y, max_h);
        pos_.x = std::clamp(new_pos.x, 0, std::max(0, screen_w - size_.x));
        pos_.y = std::clamp(new_pos.y, 0, std::max(0, screen_h - size_.y));
    } else {
        size_.x = std::max(min_size_.x, new_size.x);
        size_.y = std::max(min_size_.y, new_size.y);
        pos_ = new_pos;
    }
}

void MenuWindow::apply_loaded_size_centered(Point2i new_size, std::int32_t screen_w,
                                            std::int32_t screen_h) noexcept {
    if (!resizable_) {
        apply_layout_bounds(pos_, size_, screen_w, screen_h);
        return;
    }
    const Point2i old_size = size_;
    Point2i clamped = new_size;
    if (screen_w > 0 && screen_h > 0) {
        clamped.x = std::clamp(new_size.x, min_size_.x, std::max(min_size_.x, screen_w - 32));
        clamped.y = std::clamp(new_size.y, min_size_.y, std::max(min_size_.y, screen_h - 32));
    } else {
        clamped.x = std::max(min_size_.x, new_size.x);
        clamped.y = std::max(min_size_.y, new_size.y);
    }
    // Keep window center anchored across size changes, then clamp inside screen (0x4045EC40)
    const Point2i centered_pos{
        pos_.x - static_cast<std::int32_t>(static_cast<float>(clamped.x - old_size.x) * 0.5f),
        pos_.y - static_cast<std::int32_t>(static_cast<float>(clamped.y - old_size.y) * 0.5f),
    };
    apply_layout_bounds(centered_pos, clamped, screen_w, screen_h);
}

void MenuWindow::add_tab(MenuTab* tab) {
    if (tab) {
        tabs_.push_back(TabSlot{tab, 0.0f, 0.0f, 0, 0});
    }
}

void MenuWindow::update_and_draw(render::DrawListWrapper& dl, const InputState& input,
                                 float delta_time, float wheel_delta) {
    input.advance_time(delta_time);
    input.set_wheel_delta(wheel_delta);
    input.step_toast(delta_time);
    input.clear_frame_overlays();
    input.set_cursor(CursorType::arrow);

    if (toggle_key_ != 0 && input.is_key_pressed(toggle_key_) && !input.layout_drag_mode()) {
        is_open_ = !is_open_;
    }

    const float alpha_step = is_open_ ? (delta_time * 5.0f) : -(delta_time * 5.0f);
    open_alpha_ = std::clamp(open_alpha_ + alpha_step, 0.0f, 1.0f);

    if (!is_open_ && open_alpha_ <= 0.0f) {
        input.set_active_popup(nullptr);
        input.set_capturing_keyboard(false);
        input.set_layout_drag_mode(false);
        return;
    }
    input.set_capturing_keyboard(false);

    std::size_t visible_tabs = 0;
    for (const auto& tslot : tabs_) {
        if (tslot.tab && tslot.tab->is_visible()) {
            ++visible_tabs;
        }
    }
    if (!tabs_.empty() &&
        (active_tab_ >= tabs_.size() || !tabs_[active_tab_].tab ||
         !tabs_[active_tab_].tab->is_visible())) {
        for (std::size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i].tab && tabs_[i].tab->is_visible()) {
                active_tab_ = static_cast<std::uint32_t>(i);
                break;
            }
        }
    }

    const std::int32_t chrome_h = (visible_tabs > 1) ? 125 : 63;
    content_rect_ = {pos_.x + 1, pos_.y + 55, size_.x - 2, size_.y - chrome_h};

    const std::int32_t search_w = static_cast<std::int32_t>(static_cast<float>(size_.x) * 0.2f);
    const Point2i search_pos{pos_.x + size_.x - search_w - 18, pos_.y + 15};
    constexpr std::int32_t kSearchH = 25;
    const std::int32_t go_back_w = dl.calc_text_size("Go Back").x + 24;
    const Point2i go_back_pos{search_pos.x - (go_back_w + 6), search_pos.y};

    if (header_search_ && !header_search_->text_value().empty()) {
        input.set_searching(true);
    }

    const bool was_searching = input.is_searching();
    if (visible_tabs > 1 && input.input_allowed() && !input.active_popup() && !is_dragging_) {
        if (input.is_searching()) {
            if (input.is_key_pressed(kButtonMouseLeft)) {
                const Rect2i search_scope{pos_.x, pos_.y, size_.x, size_.y - 70};
                const bool inside_scope =
                    input.is_mouse_in_rect({search_scope.x, search_scope.y},
                                           {search_scope.w, search_scope.h});
                const bool on_go_back = input.is_mouse_in_rect(go_back_pos, {go_back_w, kSearchH});
                if (!inside_scope || on_go_back) {
                    if (header_search_) {
                        header_search_->clear_text();
                        header_search_->reset_focus(true);
                    }
                    input.set_searching(false);
                    input.set_active_popup(nullptr);
                }
            }
        } else if (input.is_key_pressed(kButtonMouseLeft) &&
                   input.is_mouse_in_rect(search_pos, {search_w, kSearchH})) {
            input.set_searching(true);
        }
    }

    if (is_dragging_) {
        if (input.is_key_down(kButtonMouseLeft)) {
            const Point2i m = input.mouse_pos();
            drag_pos_.x += m.x - drag_start_mouse_.x;
            drag_pos_.y += m.y - drag_start_mouse_.y;
            drag_start_mouse_ = m;
            if (input.is_key_down(kButtonLeftAlt)) {
                pos_.x = drag_pos_.x + std::abs(drag_pos_.x % 10 - 10);
                pos_.y = drag_pos_.y + std::abs(drag_pos_.y % 10 - 10);
            } else {
                pos_ = drag_pos_;
            }
        } else {
            is_dragging_ = false;
            drag_start_mouse_ = input.mouse_pos();
            input.mark_layout_dirty();
        }
    } else if (is_resizing_) {
        if (input.is_key_down(kButtonMouseLeft)) {
            const Point2i m = input.mouse_pos();
            resize_delta_.x = m.x - pos_.x;
            resize_delta_.y = m.y - pos_.y;
            size_.x = std::max(min_size_.x, resize_delta_.x - resize_offset_.x);
            size_.y = std::max(min_size_.y, resize_delta_.y - resize_offset_.y);
        } else {
            is_resizing_ = false;
            resize_delta_ = input.mouse_pos();
            input.mark_layout_dirty();
        }
    } else if (input.input_allowed() && !input.active_popup() && !locked_ &&
               !input.layout_drag_mode()) {
        const bool on_header_search =
            header_search_ != nullptr &&
            input.is_mouse_in_rect(search_pos, {search_w, kSearchH});
        const bool on_go_back =
            input.is_searching() && input.is_mouse_in_rect(go_back_pos, {go_back_w, kSearchH});
        if (!on_header_search && !on_go_back && input.is_key_pressed(kButtonMouseLeft) &&
            input.is_mouse_in_rect(pos_, {size_.x, 55})) {
            is_dragging_ = true;
            drag_start_mouse_ = input.mouse_pos();
            drag_pos_ = pos_;
            input.set_active_popup(nullptr);
        }
        if (resizable_ &&
            input.is_mouse_in_rect({pos_.x + size_.x - 12, pos_.y + size_.y - 12}, {12, 12}) &&
            input.is_key_pressed(kButtonMouseLeft)) {
            is_resizing_ = true;
            const Point2i m = input.mouse_pos();
            resize_offset_.x = m.x - (pos_.x + size_.x);
            resize_offset_.y = m.y - (pos_.y + size_.y);
            resize_delta_.x = m.x - pos_.x;
            resize_delta_.y = m.y - pos_.y;
        }
    }

    content_rect_ = {pos_.x + 1, pos_.y + 55, size_.x - 2, size_.y - chrome_h};

    const float eased_open = ease_inout_sine(open_alpha_);
    dl.set_alpha(eased_open);
    dl.push_clip_rect({pos_.x - 1, pos_.y - 1}, {size_.x + 2, size_.y + 2}, true);

    // Window outer border + #292929 surface (0x40461539..0x40461583, 9px rounding)
    dl.add_filled_rounded_rect({pos_.x - 1, pos_.y - 1}, {size_.x + 2, size_.y + 2},
                               render::Color4u8::from_abgr(0xB4000000u), 9.0f);
    dl.add_filled_rounded_rect(pos_, size_, render::Color4u8::from_abgr(0xFF292929u), 9.0f);

    // Header (0xFF292929): 270x55 hourglass+wordmark on left + accent line at y+54 + Search...
    dl.add_logo(pos_, {render::kLogoWidth, render::kLogoHeight});
    dl.add_filled_rect({pos_.x, pos_.y + 54}, {size_.x, 1}, kAccent);
    if (header_search_) {
        header_search_->draw(search_pos, search_w, dl, input, delta_time);
    }

    // "Go Back" button next to search box when search mode is active (0x4046222e..0x40462490)
    if (visible_tabs > 1 && input.is_searching()) {
        dl.add_filled_rounded_rect(go_back_pos, {go_back_w, kSearchH},
                                   render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);
        dl.add_filled_rounded_rect({go_back_pos.x + 1, go_back_pos.y + 1},
                                   {go_back_w - 2, kSearchH - 2},
                                   render::Color4u8::from_abgr(0xFF222222u), 2.0f);
        const bool go_back_hov =
            !input.active_popup() && input.is_mouse_in_rect(go_back_pos, {go_back_w, kSearchH});
        const bool go_back_down = go_back_hov && input.is_key_down(kButtonMouseLeft);
        const auto go_back_col =
            go_back_down ? kAccent
                         : (go_back_hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                        : render::Color4u8::from_abgr(0xFF7F7F7Fu));
        dl.add_text({go_back_pos.x + go_back_w / 2, go_back_pos.y + kSearchH / 2}, go_back_col,
                    "Go Back", render::TextAlign::center);
    }

    // Content area background (0x404618ef: 0xFF1D1D1D)
    dl.add_filled_rect({content_rect_.x, content_rect_.y}, {content_rect_.w, content_rect_.h},
                       render::Color4u8::from_abgr(0xFF1D1D1Du));

    // Bottom tab bar on 0xFF292929 with accent top divider (0x40461904..0x40462839)
    if (visible_tabs > 1) {
        const std::int32_t tab_y = pos_.y + content_rect_.h + 55;
        dl.add_filled_rect({pos_.x, tab_y - 1}, {size_.x, 1}, kAccent);

        std::int32_t tab_x =
            pos_.x + static_cast<std::int32_t>(static_cast<float>(size_.x) * 0.5f -
                                               static_cast<float>(visible_tabs) * 37.5f);
        for (std::size_t i = 0; i < tabs_.size(); ++i) {
            if (!tabs_[i].tab || !tabs_[i].tab->is_visible()) {
                tabs_[i].hover_alpha = 0.0f;
                tabs_[i].active_alpha = 0.0f;
                continue;
            }
            const bool hovered = !is_dragging_ && !is_resizing_ && !was_searching &&
                                 !input.is_searching() && !input.layout_drag_mode() &&
                                 input.is_mouse_in_rect({tab_x, tab_y}, {75, 70});
            if (hovered && input.input_allowed() && !input.active_popup() &&
                input.is_key_pressed(kButtonMouseLeft)) {
                if (active_tab_ != i) {
                    input.set_active_popup(nullptr);
                }
                active_tab_ = static_cast<std::uint32_t>(i);
            }
            const float h_delta =
                (hovered || (!input.is_searching() && active_tab_ == i)) ? (delta_time * 4.0f)
                                                                         : -(delta_time * 4.0f);
            tabs_[i].hover_alpha = std::clamp(tabs_[i].hover_alpha + h_delta, 0.0f, 1.0f);

            const float a_delta =
                (!input.is_searching() && active_tab_ == i) ? (delta_time * 4.0f)
                                                            : -(delta_time * 4.0f);
            tabs_[i].active_alpha = std::clamp(tabs_[i].active_alpha + a_delta, 0.0f, 1.0f);

            const float hover_t = ease_inout_sine(tabs_[i].hover_alpha);
            const float active_t = ease_inout_sine(tabs_[i].active_alpha);

            if (hover_t > 0.0f) {
                auto pill_col =
                    render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                       render::Color4u8::from_abgr(0xFF303030u), hover_t);
                pill_col.a = static_cast<std::uint8_t>(hover_t * 255.0f);
                dl.add_filled_rounded_rect({tab_x, tab_y + 8}, {75, 54}, pill_col, 8.0f);
            }

            const auto tab_col =
                (!input.is_searching() && active_tab_ == i)
                    ? render::color_lerp(render::Color4u8::from_abgr(0xFFBEBEBEu),
                                         render::Color4u8::from_abgr(0xFFE6E6E6u), active_t)
                    : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                         render::Color4u8::from_abgr(0xFFBEBEBEu), hover_t);
            const auto icon_id = tabs_[i].tab->icon_id();
            const auto icon_sz = dl.menu_icon_size(icon_id);
            const auto label_sz = dl.calc_text_size_bold(tabs_[i].tab->name());
            if (icon_sz.x > 0 && icon_sz.y > 0) {
                const std::int32_t total_h = icon_sz.y + label_sz.y + 6;
                const std::int32_t icon_y = tab_y + 35 - total_h / 2;
                const std::int32_t icon_x = tab_x + 37 - icon_sz.x / 2;
                dl.add_menu_icon({icon_x, icon_y}, tab_col, icon_id);
                dl.add_text_bold({tab_x + 37, icon_y + icon_sz.y + 6 + label_sz.y / 2}, tab_col,
                                 tabs_[i].tab->name(), render::TextAlign::center);
            } else if (!tabs_[i].tab->icon_glyph().empty()) {
                dl.add_icon({tab_x + 37, tab_y + 26}, tab_col, tabs_[i].tab->icon_glyph(),
                            render::TextAlign::center);
                dl.add_text_bold({tab_x + 37, tab_y + 52}, tab_col, tabs_[i].tab->name(),
                                 render::TextAlign::center);
            } else {
                dl.add_text_bold({tab_x + 37, tab_y + 35}, tab_col, tabs_[i].tab->name(),
                                 render::TextAlign::center);
            }
            tab_x += 75;
        }

        // Bottom-right Rage / Legit mode toggle button (0x404624BF..0x40462839)
        // Always rendered when visible_tabs > 1; click toggles mode only when not searching.
        {
            const Point2i mode_pos{pos_.x + size_.x - 67, pos_.y + size_.y - 60};
            const Point2i mode_sz{50, 50};
            const bool mode_hovered = !is_dragging_ && !is_resizing_ && !input.layout_drag_mode() &&
                                      input.input_allowed() && !input.active_popup() &&
                                      input.is_mouse_in_rect(mode_pos, mode_sz);
            if (!was_searching && !input.is_searching() && mode_hovered &&
                input.is_key_pressed(kButtonMouseLeft)) {
                legit_mode_ = !legit_mode_;
                mode_toggle_time_ = input.current_time();
                input.set_active_popup(nullptr);
            }
            const bool mode_highlight =
                mode_hovered || ((input.current_time() - mode_toggle_time_) <= 1.0f);
            const float mode_delta =
                mode_highlight ? (delta_time * 2.0f) : -(delta_time * 2.0f);
            mode_hover_alpha_ = std::clamp(mode_hover_alpha_ + mode_delta, 0.0f, 1.0f);
            const float mode_t = ease_inout_sine(mode_hover_alpha_);

            dl.add_filled_rounded_rect(mode_pos, mode_sz,
                                       render::Color4u8::from_abgr(0xFF1D1D1Du), 8.0f);
            dl.add_outlined_rect(mode_pos, mode_sz, render::Color4u8::from_abgr(0xFF171717u), 8.0f,
                                 0);

            const auto mode_col = render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                                     render::Color4u8::from_abgr(0xFFBEBEBEu),
                                                     mode_t);
            const render::MenuIconId mode_icon =
                legit_mode_ ? render::MenuIconId::legit_btn : render::MenuIconId::rage_btn;
            const auto mode_icon_sz = dl.menu_icon_size(mode_icon);
            const char* mode_label = legit_mode_ ? "Legit" : "Rage";
            if (mode_icon_sz.x > 0 && mode_icon_sz.y > 0) {
                dl.add_menu_icon({mode_pos.x + 25 - mode_icon_sz.x / 2,
                                  mode_pos.y + 30 - mode_icon_sz.y},
                                 mode_col, mode_icon);
                dl.add_text_bold({mode_pos.x + 26, mode_pos.y + mode_icon_sz.y + 6}, mode_col,
                                 mode_label, render::TextAlign::center_x);
            } else {
                dl.add_icon({mode_pos.x + 25, mode_pos.y + 18}, mode_col, "A",
                            render::TextAlign::center);
                dl.add_text_bold({mode_pos.x + 26, mode_pos.y + 39}, mode_col, mode_label,
                                 render::TextAlign::center_x);
            }
        }
    }

    const std::string_view search_query =
        header_search_ ? header_search_->text_value() : std::string_view{};
    const bool fade_active = is_dragging_ || (open_alpha_ != 1.0f);

    if (input.is_searching()) {
        search_subtab_.set_auto_balance(true);
        search_subtab_.set_allow_reorder(false);
        search_subtab_.clear_groupboxes();
        for (const auto& tslot : tabs_) {
            if (!tslot.tab || !tslot.tab->is_visible() ||
                tslot.tab->name() == "Scripts" || tslot.tab->name() == " Scripts") {
                continue;
            }
            std::size_t visible_subtab_count = 0;
            for (const auto& sslot : tslot.tab->subtabs()) {
                if (sslot.subtab && sslot.subtab->base_visible()) {
                    ++visible_subtab_count;
                }
            }
            for (const auto& sslot : tslot.tab->subtabs()) {
                if (!sslot.subtab || !sslot.subtab->base_visible()) {
                    continue;
                }
                for (const auto& gslot : sslot.subtab->groups()) {
                    if (!gslot.groupbox) {
                        continue;
                    }
                    std::string path = tslot.tab->name();
                    path += " > ";
                    if (visible_subtab_count > 1) {
                        path += sslot.subtab->name();
                        path += " > ";
                    }
                    path += gslot.groupbox->title();
                    gslot.groupbox->set_search_title(std::move(path));
                    search_subtab_.add_groupbox(gslot.groupbox, 0);
                }
            }
        }
        set_search_render_state(true, search_query);
        set_force_search_match(false);
        search_subtab_.set_rect(content_rect_);
        search_subtab_.draw(dl, input, delta_time, wheel_delta, fade_active);
        set_force_search_match(false);
        set_search_render_state(false, {});
    } else if (!tabs_.empty()) {
        active_tab_ = static_cast<std::uint32_t>(
            std::clamp(static_cast<std::int32_t>(active_tab_), 0,
                       static_cast<int>(tabs_.size()) - 1));
        MenuTab* active = tabs_[active_tab_].tab;
        if (active) {
            active->set_rect(content_rect_);
            active->draw(dl, input, delta_time, wheel_delta, fade_active);
        }
    }

    // 12-strip bottom-right resize grip (0x40461589..0x40461698)
    if (resizable_ && !locked_ && !input.layout_drag_mode()) {
        const bool grip_hov =
            input.is_mouse_in_rect({pos_.x + size_.x - 12, pos_.y + size_.y - 12}, {12, 12});
        if (grip_hov || is_resizing_) {
            input.set_cursor(CursorType::resize_nwse);
        }
        const auto grip_col = is_resizing_
                                  ? render::Color4u8{kAccent.r, kAccent.g, kAccent.b, 200}
                                  : (grip_hov ? render::Color4u8{kAccent.r, kAccent.g, kAccent.b, 150}
                                              : render::Color4u8::from_abgr(0x96151515u));
        for (std::int32_t line = 1, i = 12; i >= 1; ++line, --i) {
            dl.add_filled_rect({pos_.x + size_.x - i, pos_.y + size_.y - line},
                               {std::min<std::int32_t>(8, i), 1}, grip_col);
        }
    }

    dl.pop_clip_rect();

    // Unclipped inline swatch/widget hover badge (0x4043678f..0x40436894)
    if (const auto& badge = input.hover_badge(); badge.active && !badge.text.empty()) {
        const Point2i txt_sz = dl.calc_text_size(badge.text);
        const std::int32_t badge_w = txt_sz.x + 12;
        const std::int32_t bx = badge.pos.x + badge.size.x / 2 - badge_w / 2;
        const std::int32_t by = badge.pos.y - 21;
        dl.add_filled_rect({bx, by}, {badge_w, 20},
                           render::Color4u8::from_abgr(0xFF2D2D2Du));
        dl.add_filled_rect({bx + 1, by + 1}, {badge_w - 2, 18},
                           render::Color4u8::from_abgr(0xFF1C1C1Cu));
        dl.add_text({bx + 6, by + 3}, render::Color4u8::from_abgr(0xFFDCDCDCu), badge.text,
                    render::TextAlign::left);
    }

    if (void* popup = input.active_popup()) {
        static_cast<Element*>(popup)->draw_overlay(dl, input);
    }

    // Global [?] tooltip, [!] warning, and toast overlays (0x4043FB70 / 0x4043FF20)
    const auto draw_tip_box = [&](const TooltipRequest& req, render::Color4u8 inner_col,
                                  render::Color4u8 txt_col, bool small_font) {
        if (!req.active || req.lines.empty() || req.alpha <= 0.0f) {
            return;
        }
        const float tip_alpha = ease_inout_sine(req.alpha);
        if (tip_alpha <= 0.0f) {
            return;
        }
        std::int32_t max_w = 0;
        std::int32_t line_h = 0;
        for (const auto& line : req.lines) {
            const Point2i sz =
                small_font ? dl.calc_text_size_small(line) : dl.calc_text_size(line);
            max_w = std::max(max_w, sz.x + 12);
            line_h = std::max(line_h, sz.y);
        }
        if (line_h <= 0) {
            line_h = 13;
        }
        const std::int32_t box_w = max_w;
        const std::int32_t box_h = static_cast<std::int32_t>(req.lines.size()) * line_h + 10;
        const std::int32_t bx = req.anchor.x - box_w / 2;
        const std::int32_t by = req.anchor.y - (box_h + 13);

        const float prev_alpha = dl.alpha();
        dl.set_alpha(prev_alpha * tip_alpha);
        dl.add_filled_rounded_rect({bx, by}, {box_w, box_h},
                                   render::Color4u8::from_abgr(0xFF292929u), 2.0f);
        dl.add_filled_rounded_rect({bx + 1, by + 1}, {box_w - 2, box_h - 2}, inner_col, 2.0f);
        std::int32_t ty = by + 5;
        for (const auto& line : req.lines) {
            if (small_font) {
                dl.add_text_small({bx + 5, ty}, txt_col, line, render::TextAlign::left);
            } else {
                dl.add_text({bx + 5, ty}, txt_col, line, render::TextAlign::left);
            }
            ty += line_h;
        }
        dl.set_alpha(prev_alpha);
    };

    draw_tip_box(input.tooltip(), render::Color4u8::from_abgr(0xFF1D1D1Du),
                 render::Color4u8::from_abgr(0xFFD2D2D2u), false);
    draw_tip_box(input.warning(), render::Color4u8::from_abgr(0xFF1C1C1Cu),
                 render::Color4u8::from_abgr(0xFFDCDCDCu), true);

    if (const auto& toast = input.toast(); toast.active && toast.timer > 0.0f && !toast.text.empty()) {
        const float toast_alpha = ease_inout_sine(std::clamp(toast.timer * 3.0f, 0.0f, 1.0f));
        const Point2i sz = dl.calc_text_size(toast.text);
        const std::int32_t bw = sz.x + 12;
        const std::int32_t bh = sz.y + 10;
        const Point2i anchor = input.toast_anchor();
        const std::int32_t bx = anchor.x - bw / 2;
        const std::int32_t by = anchor.y - (bh + 8);
        const float prev_alpha = dl.alpha();
        dl.set_alpha(prev_alpha * toast_alpha);
        dl.add_filled_rounded_rect({bx, by}, {bw, bh},
                                   render::Color4u8::from_abgr(0xFF292929u), 2.0f);
        dl.add_filled_rounded_rect({bx + 1, by + 1}, {bw - 2, bh - 2},
                                   render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);
        dl.add_text({bx + 6, by + 5}, kAccent, toast.text, render::TextAlign::left);
        dl.set_alpha(prev_alpha);
    }

    // Drag-reorder list card cursor (0x40432877..0x40432A12)
    if (input.cursor() == CursorType::drag_cross) {
        const Point2i m = input.mouse_pos();
        dl.add_filled_rect({m.x + 12, m.y + 12}, {10, 11},
                           render::Color4u8::from_abgr(0xFF000000u));
        dl.add_filled_rect({m.x + 13, m.y + 13}, {8, 9},
                           render::Color4u8::from_abgr(0xFFFFFFFFu));
        for (std::int32_t row = 0; row < 4; ++row) {
            dl.add_filled_rect({m.x + 14, m.y + 14 + row * 2}, {6, 1},
                               render::Color4u8::from_abgr(0xFF000000u));
        }
    }

    dl.set_alpha(1.0f);
}

} // namespace primordial::ui
