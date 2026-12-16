#include "primordial/ui/checkbox.hpp"
#include "primordial/render/draw_list.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

namespace primordial::ui {

namespace {
constexpr std::int32_t kButtonMouseLeft = 107;
#define kAccent (primordial::ui::accent_color())

bool g_in_search_render = false;
bool g_force_search_match = false;
std::string_view g_search_query{};
} // namespace

bool in_search_render() noexcept {
    return g_in_search_render;
}

bool force_search_match() noexcept {
    return g_force_search_match;
}

std::string_view search_query_view() noexcept {
    return g_search_query;
}

void set_search_render_state(bool active, std::string_view query) noexcept {
    g_in_search_render = active;
    g_search_query = active ? query : std::string_view{};
}

void set_force_search_match(bool force) noexcept {
    g_force_search_match = force;
}

bool contains_icase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    const auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                                [](char a, char b) noexcept {
                                    return std::tolower(static_cast<unsigned char>(a)) ==
                                           std::tolower(static_cast<unsigned char>(b));
                                });
    return it != haystack.end();
}

bool Element::is_visible() const noexcept {
    if (!visible_) {
        return false;
    }
    if (!g_in_search_render || g_force_search_match || g_search_query.empty()) {
        return true;
    }
    if (contains_icase(display_label(), g_search_query)) {
        return true;
    }
    for (const auto& line : desc_lines_) {
        if (contains_icase(line, g_search_query)) {
            return true;
        }
    }
    return false;
}

void Element::set_desc_text(std::string_view text) {
    desc_lines_.clear();
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos) {
            if (start < text.size()) {
                desc_lines_.emplace_back(text.substr(start));
            }
            break;
        }
        desc_lines_.emplace_back(text.substr(start, nl - start));
        start = nl + 1;
    }
}

void Element::add_warning(std::function<bool()> condition, std::vector<std::string> lines) {
    warnings_.push_back(WarningEntry{std::move(condition), std::move(lines)});
}

void Element::reset_focus(bool recursive) noexcept {
    hover_alpha_ = 0.0f;
    active_alpha_ = 0.0f;
    desc_hover_alpha_ = 0.0f;
    warn_hover_alpha_ = 0.0f;
    focus_state_ = 0;
    if (recursive) {
        for (Element* child : children_) {
            if (child) {
                child->reset_focus(true);
            }
        }
    }
}

void Element::draw_badges(Point2i text_end, std::int32_t row_h, const render::DrawListWrapper& dl,
                          const InputState& input, float delta_time) {
    const std::int32_t cy = text_end.y;
    // 0x40442060: outer radius = row_h - 7 (7px), inner radius = row_h - 8 (6px), 48 segs.
    const std::int32_t kOuterR = std::max(5, row_h - 7);
    const std::int32_t kInnerR = std::max(4, row_h - 8);
    constexpr int kCircleSegments = 48;
    std::int32_t cx = text_end.x + kOuterR + 5;

    // 0x40442060 / 0x404419F0: [?] description tooltip circle
    if (!desc_lines_.empty()) {
        const Point2i center{cx, cy};
        dl.add_circle_filled(center, static_cast<float>(kOuterR),
                             render::Color4u8::from_abgr(0xFF292929u), kCircleSegments);
        dl.add_circle_filled(center, static_cast<float>(kInnerR),
                             render::Color4u8::from_abgr(0xFF1D1D1Du), kCircleSegments);
        dl.add_text_bold({center.x, center.y - 1}, render::Color4u8::from_abgr(0xFF505050u), "?",
                         render::TextAlign::center, render::text_none);

        const bool hov =
            !input.active_popup() &&
            input.is_mouse_in_rect({center.x - kOuterR, center.y - kOuterR},
                                   {kOuterR * 2, kOuterR * 2});
        if (hov) {
            input.set_cursor(CursorType::hand);
        }
        const float step = hov ? (delta_time * 4.0f) : -(delta_time * 4.0f);
        desc_hover_alpha_ = std::clamp(desc_hover_alpha_ + step, 0.0f, 1.0f);
        if (desc_hover_alpha_ > 0.0f) {
            input.submit_tooltip(center, desc_lines_, ease_inout_sine(desc_hover_alpha_));
        }
        cx += row_h + 2;
    } else {
        desc_hover_alpha_ = 0.0f;
    }

    // 0x40442160 / 0x40441C20: [!] warning badge when all conditions hold
    if (!warnings_.empty()) {
        bool all_true = true;
        std::vector<std::string> merged_lines;
        for (const auto& w : warnings_) {
            if (w.condition && !w.condition()) {
                all_true = false;
                break;
            }
            for (const auto& l : w.lines) {
                merged_lines.push_back(l);
            }
        }
        if (all_true && !merged_lines.empty()) {
            const Point2i center{cx, cy};
            dl.add_circle_filled(center, static_cast<float>(kOuterR), kAccent, kCircleSegments);
            dl.add_circle_filled(center, static_cast<float>(kInnerR),
                                 render::Color4u8::from_abgr(0xFF1C1C1Cu), kCircleSegments);
            dl.add_text_bold({center.x + 1, center.y - 1}, kAccent, "!",
                             render::TextAlign::center, render::text_none);

            const bool hov =
                !input.active_popup() &&
                input.is_mouse_in_rect({center.x - kOuterR, center.y - kOuterR},
                                       {kOuterR * 2, kOuterR * 2});
            if (hov) {
                input.set_cursor(CursorType::hand);
            }
            const float step = hov ? (delta_time * 4.0f) : -(delta_time * 4.0f);
            warn_hover_alpha_ = std::clamp(warn_hover_alpha_ + step, 0.0f, 1.0f);
            if (warn_hover_alpha_ > 0.0f) {
                input.submit_warning(center, merged_lines, ease_inout_sine(warn_hover_alpha_));
            }
        } else {
            warn_hover_alpha_ = 0.0f;
        }
    }
}

std::int32_t Element::draw_inline_children(Point2i row_pos, std::int32_t row_width,
                                           std::int32_t row_h, const render::DrawListWrapper& dl,
                                           const InputState& input, float delta_time) {
    if (inline_children_.empty()) {
        return 0;
    }
    std::int32_t right_cursor = row_pos.x + row_width;
    std::int32_t drawn = 0;
    for (auto it = inline_children_.rbegin(); it != inline_children_.rend(); ++it) {
        Element* child = *it;
        if (!child || !child->is_visible()) {
            continue;
        }
        const Point2i sz = child->inline_size(dl);
        if (sz.x <= 0) {
            continue;
        }
        if (drawn > 0) {
            right_cursor -= 4;
        }
        right_cursor -= sz.x;
        child->draw_inline({right_cursor, row_pos.y}, row_h, dl, input, delta_time);
        ++drawn;
    }
    if (drawn == 0) {
        return 0;
    }
    return (row_pos.x + row_width) - right_cursor + 4;
}

std::int32_t Label::draw(Point2i pos, std::int32_t width,
                         const render::DrawListWrapper& dl,
                         const InputState& input, float delta_time) {
    constexpr std::int32_t kRowH = 14;
    const std::int32_t inline_w = draw_inline_children(pos, width, kRowH, dl, input, delta_time);
    bounds_ = {pos.x, pos.y, std::max(0, width - inline_w), kRowH};

    const bool dimmed_off = (inline_children_.size() == 1 && inline_children_[0] &&
                             inline_children_[0]->is_off_keybind());
    const bool hovered =
        input.is_mouse_in_rect(pos, {std::max(1, width - inline_w), kRowH});
    const float hover_step = hovered ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + hover_step, 0.0f, 1.0f);

    const auto text_col =
        dimmed_off ? render::Color4u8::from_abgr(0xFF7F7F7Fu)
                   : render::color_lerp(render::Color4u8::from_abgr(0xFFBEBEBEu),
                                        render::Color4u8::from_abgr(0xFFD2D2D2u),
                                        ease_inout_sine(hover_alpha_));
    const std::string_view disp = display_label();
    dl.add_text({pos.x, pos.y + kRowH / 2}, text_col, disp, render::TextAlign::center_y);
    const auto sz = dl.calc_text_size(disp);
    draw_badges({pos.x + sz.x, pos.y + kRowH / 2}, kRowH, dl, input, delta_time);
    return kRowH + 7;
}

Checkbox::Checkbox(std::string label, bool default_val) noexcept
    : label_(std::move(label)), value_(default_val), check_alpha_(default_val ? 1.0f : 0.0f) {}

std::int32_t Checkbox::draw(Point2i pos, std::int32_t width,
                            const render::DrawListWrapper& dl,
                            const InputState& input, float delta_time) {
    constexpr std::int32_t kBoxSize = 14;
    const std::int32_t inline_w =
        draw_inline_children(pos, width, kBoxSize, dl, input, delta_time);
    bounds_ = {pos.x, pos.y, kBoxSize, kBoxSize};

    const bool can_click = input.input_allowed() && !input.active_popup();
    const bool hovered =
        input.is_mouse_in_rect(pos, {std::max(kBoxSize, width - inline_w), kBoxSize});
    if (hovered && can_click && input.is_key_pressed(kButtonMouseLeft)) {
        value_ = !value_;
    }

    const float hover_step = hovered ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + hover_step, 0.0f, 1.0f);

    const float check_step = value_ ? (delta_time * 4.0f) : -(delta_time * 4.0f);
    check_alpha_ = std::clamp(check_alpha_ + check_step, 0.0f, 1.0f);

    const float hov_t = ease_inout_sine(hover_alpha_);
    const float chk_t = ease_inout_sine(check_alpha_);

    // Exact geometry & colors from ui_checkbox_render (0x40435660):
    // Outer: pos, {kBoxSize - 1, kBoxSize - 1}, rounding 2.0f.
    // Inner & gradient: {pos.x + 1, pos.y + 1}, {kBoxSize - 3, kBoxSize - 3}.
    {
        auto border = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                         render::Color4u8::from_abgr(0xFF3C3C3Cu), hov_t);
        border.a = static_cast<std::uint8_t>((1.0f - chk_t) * 255.0f);
        dl.add_filled_rect(pos, {kBoxSize - 1, kBoxSize - 1}, border, 2.0f);
        dl.add_filled_rect({pos.x + 1, pos.y + 1}, {kBoxSize - 3, kBoxSize - 3},
                           render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);
    }

    {
        const auto a_top = static_cast<std::uint8_t>(chk_t * 255.0f);
        const auto a_bot = static_cast<std::uint8_t>(chk_t * 150.0f);
        if (chk_t > 0.0f) {
            dl.add_gradient_rect({pos.x + 1, pos.y + 1}, {kBoxSize - 3, kBoxSize - 3},
                                 render::Color4u8{kAccent.r, kAccent.g, kAccent.b, a_top},
                                 render::Color4u8{kAccent.r, kAccent.g, kAccent.b, a_bot}, false,
                                 2.0f);
        }
        dl.add_outlined_rect(pos, {kBoxSize - 1, kBoxSize - 1}, render::Color4u8{34, 34, 34, a_top},
                             2.0f);
        if (check_alpha_ > 0.0f) {
            dl.add_checkmark({pos.x + 2, pos.y + 2}, static_cast<float>(kBoxSize - 5),
                             render::Color4u8{29, 29, 29, a_top});
        }
    }

    const auto text_col =
        value_ ? render::Color4u8::from_abgr(0xFFD2D2D2u)
               : render::color_lerp(render::Color4u8::from_abgr(0xFFBEBEBEu),
                                    render::Color4u8::from_abgr(0xFFD2D2D2u), hov_t);
    const std::string_view disp = display_label();
    const std::int32_t text_x = pos.x + kBoxSize + 6;
    const std::int32_t text_y = pos.y + kBoxSize / 2 - 2;
    dl.add_text({text_x, text_y}, text_col, disp, render::TextAlign::center_y);

    const auto sz = dl.calc_text_size(disp);
    draw_badges({text_x + sz.x, pos.y + (kBoxSize - 1) / 2}, kBoxSize, dl, input, delta_time);

    return kBoxSize + 7;
}

} // namespace primordial::ui
