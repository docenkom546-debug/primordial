#include "primordial/ui/menu_window.hpp"
#include "primordial/render/draw_list.hpp"

#include <algorithm>
#include <cmath>

namespace primordial::ui {

namespace {
constexpr std::int32_t kButtonMouseLeft = 107;
#define kAccent (primordial::ui::accent_color())
} // namespace

bool MenuSubtab::is_visible() const noexcept {
    if (!visible_) { // sub_40459510
        return false;
    }
    for (const auto& slot : groups_) { // sub_404594E0
        if (slot.groupbox && slot.groupbox->is_visible()) {
            return true;
        }
    }
    return false;
}

void MenuSubtab::add_groupbox(Groupbox* groupbox, std::int32_t column) {
    if (groupbox) {
        groups_.push_back(GroupboxSlot{groupbox, column});
    }
}

void MenuSubtab::apply_groupbox_reorder(Groupbox* dragged, Point2i drag_pos) {
    if (!dragged || column_count_ <= 0) {
        return;
    }
    const std::int32_t col_w = (rect_.w - 16 * (column_count_ + 1)) / column_count_;
    std::int32_t target_col = 0;
    for (std::int32_t c = 0; c < column_count_; ++c) {
        if (drag_pos.x + col_w / 2 >= rect_.x + 16 + c * (col_w + 16)) {
            target_col = c;
        }
    }

    auto it = std::find_if(groups_.begin(), groups_.end(),
                           [dragged](const GroupboxSlot& s) { return s.groupbox == dragged; });
    if (it == groups_.end()) {
        return;
    }
    it->column = target_col;

    // Reorder within groups_ so vertical order matches current drag Y midpoint against siblings
    const std::int32_t drag_mid_y = drag_pos.y + dragged->header_height() / 2;
    GroupboxSlot moving = *it;
    groups_.erase(it);

    auto insert_it = groups_.end();
    for (auto cur = groups_.begin(); cur != groups_.end(); ++cur) {
        if (!cur->groupbox || !cur->groupbox->is_visible()) {
            continue;
        }
        const std::int32_t slot_col = std::clamp(cur->column, 0, column_count_ - 1);
        if (slot_col == target_col) {
            const std::int32_t other_mid_y =
                cur->groupbox->last_pos().y + cur->groupbox->header_height() / 2;
            if (drag_mid_y < other_mid_y) {
                insert_it = cur;
                break;
            }
        }
    }
    groups_.insert(insert_it, moving);
}

void MenuSubtab::on_deactivate() noexcept {
    for (const auto& slot : groups_) {
        if (slot.groupbox) {
            slot.groupbox->reset_focus(true);
        }
    }
}

void MenuSubtab::draw(const render::DrawListWrapper& dl, const InputState& input, float delta_time,
                      float wheel_delta, bool fade_active) {
    // Determine column count (4 down to 1, minimum column width 216px, 16px padding).
    std::int32_t visible_groups = 0;
    for (const auto& slot : groups_) {
        if (slot.groupbox && slot.groupbox->is_visible()) {
            ++visible_groups;
        }
    }
    std::int32_t cols = 4;
    std::int32_t avail = rect_.w - 80;
    for (; cols >= 1; --cols) {
        column_count_ = cols;
        if (avail / cols >= 216 || cols == 1) {
            break;
        }
        avail += 16;
    }

    const std::int32_t col_w = (rect_.w - 16 * (column_count_ + 1)) / column_count_;

    // Layout pre-pass matching c_subtab__draw (0x40458020) + c_groupbox__calc_layout (0x40443DF0):
    // compute exact current-frame groupbox heights and max_scroll_ BEFORE scrollbar handling or drawing.
    std::vector<std::int32_t> col_heights(static_cast<std::size_t>(column_count_), 0);
    std::size_t layout_idx = 0;
    for (const auto& slot : groups_) {
        if (!slot.groupbox || !slot.groupbox->is_visible()) {
            continue;
        }
        const std::size_t col =
            auto_balance_
                ? (layout_idx++ % static_cast<std::size_t>(column_count_))
                : static_cast<std::size_t>(std::clamp(slot.column, 0, column_count_ - 1));
        slot.groupbox->set_width(col_w);
        const std::int32_t box_h = slot.groupbox->calc_layout(delta_time, input.layout_drag_mode());
        col_heights[col] += box_h + 16;
    }

    has_scrollbar_ = false;
    max_scroll_ = 0;
    for (std::int32_t ch : col_heights) {
        if (ch > 0) {
            ch -= 16;
        }
        if (ch > rect_.h - 32) {
            has_scrollbar_ = true;
        }
        const std::int32_t overflow = ch - rect_.h + 32;
        if (overflow > max_scroll_) {
            max_scroll_ = overflow + 1;
        }
    }

    if (has_scrollbar_) {
        if (!scrollbar_dragging_ && !input.active_popup() && wheel_delta != 0.0f &&
            input.is_mouse_in_rect({rect_.x, rect_.y}, {rect_.w, rect_.h})) {
            scroll_target_ += static_cast<std::int32_t>(wheel_delta * 18.0f);
        }

        const float track_h = static_cast<float>(rect_.h - 32);
        const float total_h = track_h + static_cast<float>(max_scroll_);
        const float thumb_h = (total_h > 0.0f) ? (track_h / total_h) * track_h : track_h;
        const float denom = std::max(1.0f, track_h - thumb_h);

        const std::int32_t thumb_x = rect_.x + rect_.w - 10;
        const std::int32_t thumb_y =
            rect_.y + static_cast<std::int32_t>(
                          (static_cast<float>(-scroll_offset_) /
                           static_cast<float>(std::max(1, max_scroll_))) *
                              denom +
                          16.0f);

        if (input.is_mouse_in_rect({thumb_x - 2, thumb_y},
                                   {8, static_cast<std::int32_t>(thumb_h)})) {
            scrollbar_hovered_ = true;
            if (input.is_key_pressed(kButtonMouseLeft)) {
                scrollbar_dragging_ = true;
                const float ratio =
                    static_cast<float>(input.mouse_pos().y - rect_.y - 16) / denom;
                drag_offset_y_ =
                    static_cast<std::int32_t>(ratio * static_cast<float>(max_scroll_) * -1.0f) -
                    scroll_offset_;
            }
        } else {
            scrollbar_hovered_ = false;
        }

        if (scrollbar_dragging_) {
            if (input.is_key_down(kButtonMouseLeft)) {
                scrollbar_hovered_ = true;
                const float ratio =
                    static_cast<float>(input.mouse_pos().y - rect_.y - 16) / denom;
                scroll_offset_ =
                    -drag_offset_y_ -
                    static_cast<std::int32_t>(ratio * static_cast<float>(max_scroll_));
            } else {
                scrollbar_dragging_ = false;
            }
        }

        if (scroll_target_ != 0) {
            const float step_mag =
                std::floor(std::fabs(static_cast<float>(scroll_target_) * 0.125f));
            const float step = (scroll_target_ > 0) ? step_mag : -step_mag;
            scroll_offset_ += static_cast<std::int32_t>(step);
            scroll_target_ = static_cast<std::int32_t>(static_cast<float>(scroll_target_) - step);
        }

        scroll_offset_ = std::clamp(scroll_offset_, -max_scroll_, 0);
    } else {
        scroll_target_ = 0;
        scrollbar_hovered_ = false;
        scrollbar_dragging_ = false;
        scroll_offset_ = 0;
    }

    const float th_step = scrollbar_hovered_ ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    scrollbar_hover_t_ = std::clamp(scrollbar_hover_t_ + th_step, 0.0f, 1.0f);

    std::vector<Point2i> cursors;
    cursors.reserve(static_cast<std::size_t>(column_count_));
    for (std::int32_t c = 0; c < column_count_; ++c) {
        cursors.push_back({rect_.x + 16 + c * (col_w + 16), rect_.y + scroll_offset_ + 16});
    }

    // 4-way layout reorder cross button at top-left {rect.x+11, rect.y+11} (0x404589E2 + sub_404768C0)
    if (allow_reorder_ && !input.is_searching() && visible_groups > 1) {
        const bool icon_hov = input.is_mouse_in_rect({rect_.x, rect_.y}, {16, 16});
        if (icon_hov && input.input_allowed() && !input.active_popup()) {
            input.set_cursor(CursorType::hand);
            if (input.is_key_pressed(kButtonMouseLeft)) {
                input.set_layout_drag_mode(!input.layout_drag_mode());
            }
        }
        const auto cross_col =
            input.layout_drag_mode()
                ? kAccent
                : (icon_hov ? render::Color4u8::from_abgr(0xFF505050u)
                            : render::Color4u8::from_abgr(0xFF3C3C3Cu));
        dl.add_reorder_cross({rect_.x + 11, rect_.y + 11}, cross_col);
    }

    // Scrollbar track & animated thumb (0x40458730): #222222 track, #292929 <-> kAccent@220 thumb
    if (has_scrollbar_) {
        const float track_h = static_cast<float>(rect_.h - 32);
        const float total_h = track_h + static_cast<float>(max_scroll_);
        const float thumb_h = (total_h > 0.0f) ? (track_h / total_h) * track_h : track_h;
        const float denom = std::max(1.0f, track_h - thumb_h);
        const std::int32_t thumb_x = rect_.x + rect_.w - 10;
        const std::int32_t thumb_y =
            rect_.y + static_cast<std::int32_t>(
                          (static_cast<float>(-scroll_offset_) /
                           static_cast<float>(std::max(1, max_scroll_))) *
                              denom +
                          16.0f);
        if (scrollbar_hovered_ || scrollbar_dragging_) {
            input.set_cursor(CursorType::hand);
        }
        dl.add_filled_rounded_rect({thumb_x, rect_.y + 16}, {4, rect_.h - 32},
                                   render::Color4u8::from_abgr(0xFF222222u), 2.0f);
        const render::Color4u8 accent_220{kAccent.r, kAccent.g, kAccent.b, 220};
        const auto thumb_col =
            scrollbar_dragging_
                ? accent_220
                : render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                     render::Color4u8::from_abgr(0xFF3D3D3Du),
                                     scrollbar_hover_t_);
        dl.add_filled_rounded_rect({thumb_x, thumb_y}, {4, static_cast<std::int32_t>(thumb_h)},
                                   thumb_col, 2.0f);
    }

    // Exact clip rect from 0x40458A59: {rect.x + 15, rect.y + 15, rect.w - 31, rect.h - 31}
    dl.push_clip_rect({rect_.x + 15, rect_.y + 15},
                      {std::max(1, rect_.w - 31), std::max(1, rect_.h - 31)}, true);

    Groupbox* dragged_box = nullptr;
    Point2i dragged_pos{};
    std::size_t balance_idx = 0;
    for (const auto& slot : groups_) {
        if (!slot.groupbox || !slot.groupbox->is_visible()) {
            continue;
        }
        const std::size_t col =
            auto_balance_
                ? (balance_idx++ % static_cast<std::size_t>(column_count_))
                : static_cast<std::size_t>(std::clamp(slot.column, 0, column_count_ - 1));
        slot.groupbox->set_width(col_w);
        slot.groupbox->draw(cursors[col], dl, input, delta_time);
        if (slot.groupbox->is_dragging_group()) {
            dragged_box = slot.groupbox;
            dragged_pos = slot.groupbox->drag_pos();
        }
        cursors[col].y += 16;
    }

    // Top/bottom 8px fade gradients matching content body (0xFF1D1D1D) from 0x40458B0E
    if (scroll_offset_ < 0) {
        dl.add_gradient_rect({rect_.x + 1, rect_.y + 15}, {rect_.w - 2, 8},
                             render::Color4u8::from_abgr(0xFF1D1D1Du),
                             render::Color4u8::from_abgr(0x001D1D1Du), false);
    }
    if (max_scroll_ > 0 && -scroll_offset_ != max_scroll_) {
        dl.add_gradient_rect({rect_.x + 1, rect_.y + rect_.h - 24}, {rect_.w - 2, 8},
                             render::Color4u8::from_abgr(0x001D1D1Du),
                             render::Color4u8::from_abgr(0xFF1D1D1Du), false);
    }

    dl.pop_clip_rect();

    if (dragged_box) {
        dragged_box->draw_drag_ghost(dl, input);
        apply_groupbox_reorder(dragged_box, dragged_pos);
        was_reordering_ = true;
    } else if (was_reordering_) {
        was_reordering_ = false;
        input.mark_layout_dirty();
    }

    const std::int32_t my = input.mouse_pos().y;
    const bool out_of_view = my < (rect_.y + 16) || my > (rect_.y + rect_.h - 16);
    const bool should_reset = fade_active || (out_of_view && !input.active_popup());
    for (const auto& slot : groups_) {
        if (slot.groupbox && slot.groupbox->is_visible()) {
            slot.groupbox->update_input(should_reset);
        }
    }
}

} // namespace primordial::ui
