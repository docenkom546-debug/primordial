#include "primordial/ui/groupbox.hpp"
#include "primordial/ui/checkbox.hpp"
#include "primordial/render/draw_list.hpp"

#include <algorithm>

namespace primordial::ui {

namespace {
constexpr std::int32_t kButtonMouseLeft = 107;
#define kAccent (primordial::ui::accent_color())
} // namespace

void Groupbox::add_element(Element* elem) {
    if (elem) {
        elements_.push_back(elem);
    }
}

bool Groupbox::is_visible() const noexcept {
    if (!base_visible()) {
        return false;
    }
    if (!in_search_render()) {
        return true;
    }
    const std::string_view query = search_query_view();
    if (query.empty()) {
        for (const Element* elem : elements_) {
            if (elem && elem->is_visible()) {
                return true;
            }
        }
        return false;
    }
    if (force_search_match()) {
        return true;
    }
    const std::string& effective_title = !search_title_.empty() ? search_title_ : title_;
    if (contains_icase(effective_title, query)) {
        return true;
    }
    for (const auto& line : desc_lines_) {
        if (contains_icase(line, query)) {
            return true;
        }
    }
    for (const Element* elem : elements_) {
        if (elem && elem->is_visible()) {
            return true;
        }
    }
    return false;
}

void Groupbox::draw(Point2i& column_cursor, const render::DrawListWrapper& dl,
                    const InputState& input, float delta_time) {
    const std::int32_t advance = draw(column_cursor, width_, dl, input, delta_time);
    column_cursor.y += advance;
}

void Groupbox::draw_drag_ghost(const render::DrawListWrapper& dl, const InputState& /*input*/) const {
    if (!dragging_group_) {
        return;
    }
    const std::int32_t header_h = header_height();
    dl.add_filled_rounded_rect({drag_pos_.x - 1, drag_pos_.y - 1}, {width_ + 2, header_h + 2},
                               render::Color4u8::from_abgr(0xFF171717u), 9.0f);
    dl.add_filled_rounded_rect(drag_pos_, {width_, header_h},
                               render::Color4u8::from_abgr(0xFF292929u), 9.0f);
    dl.add_text_bold({drag_pos_.x + 12, drag_pos_.y + header_h / 2},
                     render::Color4u8::from_abgr(0xFFE6E6E6u), title_, render::TextAlign::center_y);
}

Groupbox::LayoutMetrics Groupbox::compute_metrics() const noexcept {
    LayoutMetrics m;
    const std::int32_t header_h = header_height();
    const bool prev_force = force_search_match();
    const std::string_view query = search_query_view();
    const std::string& header_title =
        (in_search_render() && !search_title_.empty()) ? search_title_ : title_;

    m.group_matched = prev_force;
    if (in_search_render() && !m.group_matched && !query.empty()) {
        m.group_matched = contains_icase(header_title, query);
        if (!m.group_matched) {
            for (const auto& line : desc_lines_) {
                if (contains_icase(line, query)) {
                    m.group_matched = true;
                    break;
                }
            }
        }
    }

    std::int32_t elem_sum = 0;
    Element* prev_vis = nullptr;
    for (Element* elem : elements_) {
        if (!elem) {
            continue;
        }
        set_force_search_match(m.group_matched);
        const bool vis = elem->is_visible();
        if (vis) {
            m.has_visible_elem = true;
            if (!m.first_vis) {
                m.first_vis = elem;
            }
            if (prev_vis && !prev_vis->is_group_container() && !elem->is_group_container() &&
                !elem->is_top_flush() && elem->is_indented()) {
                elem_sum = std::max<std::int32_t>(0, elem_sum - 4);
            }
            elem_sum += elem->calc_height();
            prev_vis = elem;
        }
        set_force_search_match(prev_force);
    }

    std::int32_t start_off = header_h + (nested_ ? 4 : 12);
    if (m.first_vis && m.first_vis->is_top_flush()) {
        start_off = header_h + 1;
    }
    const std::int32_t content_h = start_off + elem_sum;
    m.full_height = std::max(header_h + (nested_ ? 10 : 18), content_h + (nested_ ? 4 : 6));
    const std::int32_t body_h = std::max(0, m.full_height - header_h);
    m.box_height =
        nested_
            ? m.full_height
            : (header_h + static_cast<std::int32_t>(static_cast<float>(body_h) *
                                                    ease_inout_sine(open_progress_)));
    return m;
}

std::int32_t Groupbox::calc_height() const noexcept {
    const LayoutMetrics m = compute_metrics();
    return nested_ ? (m.full_height + 8) : m.box_height;
}

std::int32_t Groupbox::calc_layout(float delta_time, bool layout_drag_mode) noexcept {
    const LayoutMetrics m = compute_metrics();
    const bool drag_collapsed = layout_drag_mode && !nested_;
    const bool target_open = m.has_visible_elem && !drag_collapsed;
    open_progress_ = std::clamp(
        open_progress_ + (target_open ? (delta_time * 3.5f) : -(delta_time * 3.5f)), 0.0f, 1.0f);
    layout_stepped_ = true;
    last_height_ = m.full_height;
    if (nested_) {
        return m.full_height;
    }
    const std::int32_t header_h = header_height();
    const std::int32_t body_h = std::max(0, m.full_height - header_h);
    return header_h + static_cast<std::int32_t>(static_cast<float>(body_h) *
                                                 ease_inout_sine(open_progress_));
}

std::int32_t Groupbox::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                            const InputState& input, float delta_time) {
    width_ = width;
    last_pos_ = pos;
    const std::int32_t header_h = header_height();
    constexpr std::int32_t kPadX = 12;

    const bool prev_force = force_search_match();
    const std::string& header_title =
        (in_search_render() && !search_title_.empty()) ? search_title_ : title_;
    const LayoutMetrics m = compute_metrics();

    const bool drag_collapsed = input.layout_drag_mode() && !nested_;
    const bool target_open = m.has_visible_elem && !drag_collapsed;
    if (!layout_stepped_) {
        open_progress_ = std::clamp(
            open_progress_ + (target_open ? (delta_time * 3.5f) : -(delta_time * 3.5f)), 0.0f,
            1.0f);
    }
    layout_stepped_ = false;

    if (drag_collapsed && open_progress_ == 0.0f && input.input_allowed()) {
        const bool hov = input.is_mouse_in_rect(pos, {width_, header_h});
        if (hov) {
            input.set_cursor(CursorType::reorder);
            if (!input.active_popup() && input.is_key_pressed(kButtonMouseLeft)) {
                dragging_group_ = true;
                drag_pos_ = pos;
                drag_mouse_ = input.mouse_pos();
            }
        }
        if (dragging_group_) {
            input.set_cursor(CursorType::reorder);
            if (input.is_key_down(kButtonMouseLeft)) {
                const Point2i mouse = input.mouse_pos();
                drag_pos_.x += mouse.x - drag_mouse_.x;
                drag_pos_.y += mouse.y - drag_mouse_.y;
                drag_mouse_ = mouse;
            } else {
                dragging_group_ = false;
            }
        }
        const float h_step =
            ((hov && !input.is_key_down(kButtonMouseLeft)) || dragging_group_) ? (delta_time * 3.5f)
                                                                               : -(delta_time * 3.5f);
        drag_hover_ = std::clamp(drag_hover_ + h_step, 0.75f, 1.0f);
    } else {
        dragging_group_ = false;
        drag_hover_ = 1.0f;
    }

    last_height_ = m.full_height;
    const std::int32_t body_h = std::max(0, m.full_height - header_h);
    const std::int32_t box_h =
        nested_
            ? m.full_height
            : (header_h + static_cast<std::int32_t>(static_cast<float>(body_h) *
                                                    ease_inout_sine(open_progress_)));

    if (dragging_group_) {
        // Rendered once on top at drag_pos_ by MenuSubtab::draw -> draw_drag_ghost (0x404426D0).
        return box_h;
    }

    const float prev_alpha = dl.alpha();
    if (!nested_ && drag_collapsed && open_progress_ == 0.0f) {
        const_cast<render::DrawListWrapper&>(dl).set_alpha(prev_alpha * drag_hover_);
    }

    if (nested_) {
        // Exact nested sub-groupbox colors from 0x404428F2 (sub_404426D0):
        // #2D2D2D -> #1C1C1C -> #242424, rounding 9.0f, NO accent divider line.
        dl.add_filled_rounded_rect(pos, {width_, box_h},
                                   render::Color4u8::from_abgr(0xFF2D2D2Du), 9.0f);
        dl.add_filled_rounded_rect({pos.x + 1, pos.y + 1}, {width_ - 2, box_h - 2},
                                   render::Color4u8::from_abgr(0xFF1C1C1Cu), 9.0f);
        dl.add_filled_rounded_rect({pos.x + 2, pos.y + 2}, {width_ - 4, box_h - 4},
                                   render::Color4u8::from_abgr(0xFF242424u), 9.0f);
        dl.push_clip_rect({pos.x, pos.y}, {width_, box_h}, true);
        dl.add_text_bold({pos.x + 12, pos.y + header_h / 2},
                         render::Color4u8::from_abgr(0xFFE6E6E6u), header_title,
                         render::TextAlign::center_y);
    } else {
        // Exact non-nested colors from sub_404426D0:
        // Border #171717, header frame #292929 (9.0f), darker body #222222 (bottom rounded 9.0f), accent divider.
        dl.add_filled_rounded_rect({pos.x - 1, pos.y - 1}, {width_ + 2, box_h + 2},
                                   render::Color4u8::from_abgr(0xFF171717u), 9.0f);
        dl.add_filled_rounded_rect(pos, {width_, box_h},
                                   render::Color4u8::from_abgr(0xFF292929u), 9.0f);
        if (open_progress_ > 0.0f && box_h > header_h + 2) {
            const auto well_alpha = static_cast<std::uint8_t>(open_progress_ * 255.0f);
            dl.add_filled_bottom_rounded_rect(
                {pos.x + 1, pos.y + header_h}, {width_ - 2, box_h - header_h - 1},
                render::Color4u8{34, 34, 34, well_alpha}, 9.0f);
            dl.add_filled_rect({pos.x, pos.y + header_h}, {width_, 1},
                               render::Color4u8{kAccent.r, kAccent.g, kAccent.b, well_alpha});
        }
        dl.push_clip_rect({pos.x, pos.y}, {width_, box_h}, true);
        dl.add_text_bold({pos.x + 12, pos.y + header_h / 2},
                         render::Color4u8::from_abgr(0xFFE6E6E6u), header_title,
                         render::TextAlign::center_y);
    }

    if (!nested_ && drag_collapsed && open_progress_ == 0.0f) {
        dl.pop_clip_rect();
        const_cast<render::DrawListWrapper&>(dl).set_alpha(prev_alpha);
        return box_h;
    }

    const std::int32_t pad_x = kPadX;
    std::int32_t start_y = pos.y + header_h + (nested_ ? 4 : 12);
    if (m.first_vis && m.first_vis->is_top_flush()) {
        start_y = pos.y + header_h + 1;
    }

    Point2i elem_pos{pos.x + pad_x, start_y};
    const std::int32_t elem_w = std::max(32, width_ - pad_x * 2);
    std::int32_t content_h = start_y - pos.y;

    // 0x404426D0 (v45 != 0.0): draw children while collapsing/expanding under the box clip rect.
    if (open_progress_ > 0.0f || nested_) {
        Element* prev_vis = nullptr;
        for (Element* elem : elements_) {
            if (!elem) {
                continue;
            }
            set_force_search_match(m.group_matched);
            if (!elem->is_visible()) {
                set_force_search_match(prev_force);
                continue;
            }
            if (prev_vis && !prev_vis->is_group_container() && !elem->is_group_container() &&
                !elem->is_top_flush() && elem->is_indented()) {
                elem_pos.y -= 4;
                content_h -= 4;
            }
            if (elem->is_group_container()) {
                const std::int32_t nested_x = pos.x + 1;
                const std::int32_t nested_w = std::max(32, width_ - 2);
                const std::int32_t advance =
                    elem->draw({nested_x, elem_pos.y}, nested_w, dl, input, delta_time);
                elem_pos.y += advance;
                content_h += advance;
            } else if (elem->is_top_flush()) {
                const std::int32_t flush_x = pos.x + 1;
                const std::int32_t flush_w = std::max(32, width_ - 2);
                const std::int32_t advance =
                    elem->draw({flush_x, elem_pos.y}, flush_w, dl, input, delta_time);
                elem_pos.y += advance;
                content_h += advance;
            } else {
                const std::int32_t indent = elem->is_indented() ? 19 : 0;
                const std::int32_t advance =
                    elem->draw({elem_pos.x + indent, elem_pos.y},
                               std::max(32, elem_w - indent), dl, input, delta_time);
                elem_pos.y += advance;
                content_h += advance;
            }
            prev_vis = elem;
            set_force_search_match(prev_force);
        }
    }
    set_force_search_match(prev_force);
    dl.pop_clip_rect();

    last_height_ = std::max(header_h + (nested_ ? 10 : 18), content_h + (nested_ ? 4 : 6));
    return nested_ ? (last_height_ + 8) : box_h;
}

void Groupbox::reset_focus(bool recursive) noexcept {
    Element::reset_focus(recursive);
    if (recursive) {
        for (Element* elem : elements_) {
            if (elem) {
                elem->reset_focus(true);
            }
        }
    }
}

void Groupbox::update_input(bool blocked) {
    if (blocked) {
        dragging_group_ = false;
        reset_focus(true);
    }
}

} // namespace primordial::ui
