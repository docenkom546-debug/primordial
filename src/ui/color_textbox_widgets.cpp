#include "primordial/ui/color_textbox_widgets.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <utility>

namespace primordial::ui {

namespace {

constexpr std::int32_t kButtonEscape = 70;
constexpr std::int32_t kButtonMouseLeft = 107;
constexpr std::int32_t kButtonMouseRight = 108;
#define kAccent (primordial::ui::accent_color())

[[nodiscard]] bool is_vk_down(int vk) noexcept {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

void copy_text_to_clipboard(std::string_view text) noexcept {
    if (!OpenClipboard(nullptr)) {
        return;
    }
    EmptyClipboard();
    if (HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1)) {
        if (void* ptr = GlobalLock(hmem)) {
            std::memcpy(ptr, text.data(), text.size());
            static_cast<char*>(ptr)[text.size()] = '\0';
            GlobalUnlock(hmem);
            SetClipboardData(CF_TEXT, hmem);
        } else {
            GlobalFree(hmem);
        }
    }
    CloseClipboard();
}

[[nodiscard]] std::string read_text_from_clipboard() noexcept {
    std::string out;
    if (!OpenClipboard(nullptr)) {
        return out;
    }
    if (HANDLE hdata = GetClipboardData(CF_TEXT)) {
        if (const char* ptr = static_cast<const char*>(GlobalLock(hdata))) {
            out = ptr;
            GlobalUnlock(hdata);
        }
    }
    CloseClipboard();
    return out;
}

[[nodiscard]] bool try_parse_hex_color(std::string_view text, render::Color4u8& out,
                                       bool allow_alpha) noexcept {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    if (!text.empty() && text.front() == '#') {
        text.remove_prefix(1);
    }
    if (text.size() != 6 && text.size() != 8) {
        return false;
    }
    std::uint32_t val = 0;
    for (char c : text) {
        std::uint32_t nibble = 0;
        if (c >= '0' && c <= '9') {
            nibble = static_cast<std::uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nibble = static_cast<std::uint32_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            nibble = static_cast<std::uint32_t>(10 + (c - 'A'));
        } else {
            return false;
        }
        val = (val << 4) | nibble;
    }
    if (text.size() == 6) {
        out.r = static_cast<std::uint8_t>((val >> 16) & 0xFFu);
        out.g = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
        out.b = static_cast<std::uint8_t>(val & 0xFFu);
        out.a = 255;
    } else {
        out.r = static_cast<std::uint8_t>((val >> 24) & 0xFFu);
        out.g = static_cast<std::uint8_t>((val >> 16) & 0xFFu);
        out.b = static_cast<std::uint8_t>((val >> 8) & 0xFFu);
        out.a = allow_alpha ? static_cast<std::uint8_t>(val & 0xFFu) : 255;
    }
    return true;
}

[[nodiscard]] std::uint8_t float_to_u8(float v) noexcept {
    const long rounded = std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f);
    return static_cast<std::uint8_t>(std::clamp(rounded, 0L, 255L));
}

[[nodiscard]] render::Color4u8 hsva_to_color(float h, float s, float v, float a) noexcept {
    const float h_wrap = h - std::floor(h);
    const float sat = std::clamp(s, 0.0f, 1.0f);
    const float val = std::clamp(v, 0.0f, 1.0f);
    const float h6 = h_wrap * 6.0f;
    const int sector = static_cast<int>(std::floor(h6)) % 6;
    const float f = h6 - std::floor(h6);
    const float p = val * (1.0f - sat);
    const float q = val * (1.0f - sat * f);
    const float t = val * (1.0f - sat * (1.0f - f));

    float rf = val;
    float gf = val;
    float bf = val;
    switch (sector) {
    case 0:
        rf = val;
        gf = t;
        bf = p;
        break;
    case 1:
        rf = q;
        gf = val;
        bf = p;
        break;
    case 2:
        rf = p;
        gf = val;
        bf = t;
        break;
    case 3:
        rf = p;
        gf = q;
        bf = val;
        break;
    case 4:
        rf = t;
        gf = p;
        bf = val;
        break;
    default:
        rf = val;
        gf = p;
        bf = q;
        break;
    }

    return {float_to_u8(rf), float_to_u8(gf), float_to_u8(bf), float_to_u8(a)};
}

void draw_checkerboard(const render::DrawListWrapper& dl, Point2i pos, Point2i size,
                       std::int32_t cell_size = 5) noexcept {
    if (size.x <= 0 || size.y <= 0 || cell_size <= 0) {
        return;
    }
    const auto dark = render::Color4u8::from_abgr(0xFF2B2B2Bu);
    const auto light = render::Color4u8::from_abgr(0xFF444444u);
    dl.push_clip_rect(pos, size, true);
    for (std::int32_t y = 0; y < size.y; y += cell_size) {
        for (std::int32_t x = 0; x < size.x; x += cell_size) {
            const bool odd = (((x / cell_size) + (y / cell_size)) & 1) != 0;
            dl.add_filled_rect({pos.x + x, pos.y + y}, {cell_size, cell_size},
                               odd ? light : dark);
        }
    }
    dl.pop_clip_rect();
}

} // namespace

// -----------------------------------------------------------------------------
// Textbox (reconstructed from sub_4045C760)
// -----------------------------------------------------------------------------

Textbox::Textbox(std::string label, std::string placeholder, std::string default_text,
                 bool search_style) noexcept
    : label_(std::move(label)), placeholder_(std::move(placeholder)),
      text_(std::move(default_text)), search_style_(search_style) {
    if (placeholder_.empty()) {
        placeholder_ = search_style_ ? "Search..." : "Enter Text";
    }
}

void Textbox::set_focused(bool state) noexcept {
    if (focused_ != state) {
        focused_ = state;
        if (!focused_) {
            all_selected_ = false;
        }
        cursor_timer_ = 0.0f;
        backspace_hold_ = 0.0f;
        backspace_repeat_ = 0.0f;
        if (focused_) {
            snapshot_key_states();
        }
    }
}

void Textbox::reset_focus(bool recursive) noexcept {
    focused_ = false;
    all_selected_ = false;
    cursor_timer_ = 0.0f;
    backspace_hold_ = 0.0f;
    backspace_repeat_ = 0.0f;
    prev_keys_.fill(false);
    Element::reset_focus(recursive);
}

void Textbox::snapshot_key_states() noexcept {
    for (int vk = 0; vk < 256; ++vk) {
        prev_keys_[static_cast<std::size_t>(vk)] = is_vk_down(vk);
    }
}

void Textbox::handle_keyboard_input(float delta_time) noexcept {
    constexpr std::size_t kMaxTextLen = 256;

    auto consume_edge = [this](int vk) noexcept -> bool {
        const bool down = is_vk_down(vk);
        const auto idx = static_cast<std::size_t>(vk);
        const bool pressed = down && !prev_keys_[idx];
        prev_keys_[idx] = down;
        return pressed;
    };

    if (consume_edge(VK_ESCAPE) || consume_edge(VK_RETURN)) {
        focused_ = false;
        all_selected_ = false;
        return;
    }

    const bool ctrl = is_vk_down(VK_CONTROL);
    if (ctrl) {
        if (consume_edge('A')) {
            all_selected_ = !text_.empty();
            return;
        }
        if (consume_edge('C')) {
            if (!text_.empty()) {
                copy_text_to_clipboard(text_);
            }
            return;
        }
        if (consume_edge('V')) {
            const std::string clip = read_text_from_clipboard();
            if (!clip.empty()) {
                if (all_selected_) {
                    text_.clear();
                    all_selected_ = false;
                }
                for (char ch : clip) {
                    if (text_.size() >= kMaxTextLen) {
                        break;
                    }
                    if (ch >= 32 && ch < 127) {
                        text_.push_back(ch);
                    }
                }
                cursor_timer_ = 0.0f;
            }
            return;
        }
    }

    // Backspace with press + hold-repeat.
    const bool back_down = is_vk_down(VK_BACK);
    if (back_down && !prev_keys_[VK_BACK]) {
        if (all_selected_) {
            text_.clear();
            all_selected_ = false;
            cursor_timer_ = 0.0f;
        } else if (!text_.empty()) {
            text_.pop_back();
            cursor_timer_ = 0.0f;
        }
        backspace_hold_ = 0.0f;
        backspace_repeat_ = 0.0f;
    } else if (back_down) {
        backspace_hold_ += delta_time;
        if (backspace_hold_ >= 0.40f) {
            backspace_repeat_ += delta_time;
            while (backspace_repeat_ >= 0.045f) {
                backspace_repeat_ -= 0.045f;
                if (!text_.empty()) {
                    text_.pop_back();
                    cursor_timer_ = 0.0f;
                }
            }
        }
    } else {
        backspace_hold_ = 0.0f;
        backspace_repeat_ = 0.0f;
    }
    prev_keys_[VK_BACK] = back_down;

    const bool shift = is_vk_down(VK_SHIFT);
    const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;

    auto push_char = [this](char ch) noexcept {
        if (all_selected_) {
            text_.clear();
            all_selected_ = false;
        }
        if (text_.size() < kMaxTextLen) {
            text_.push_back(ch);
            cursor_timer_ = 0.0f;
        }
    };

    if (consume_edge(VK_SPACE)) {
        push_char(' ');
    }

    for (int vk = 'A'; vk <= 'Z'; ++vk) {
        if (consume_edge(vk)) {
            const bool upper = (shift != caps);
            push_char(static_cast<char>(upper ? vk : (vk - 'A' + 'a')));
        }
    }

    static constexpr char kShiftedDigits[] = ")!@#$%^&*(";
    for (int vk = '0'; vk <= '9'; ++vk) {
        if (consume_edge(vk)) {
            const int d = vk - '0';
            push_char(shift ? kShiftedDigits[d] : static_cast<char>(vk));
        }
    }

    for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk) {
        if (consume_edge(vk)) {
            push_char(static_cast<char>('0' + (vk - VK_NUMPAD0)));
        }
    }

    struct OemKey {
        int vk;
        char normal;
        char shifted;
    };
    static constexpr OemKey kOemKeys[] = {
        {VK_OEM_MINUS, '-', '_'},  {VK_OEM_PLUS, '=', '+'},   {VK_OEM_PERIOD, '.', '>'},
        {VK_OEM_COMMA, ',', '<'},  {VK_OEM_2, '/', '?'},      {VK_OEM_1, ';', ':'},
        {VK_OEM_7, '\'', '"'},     {VK_OEM_4, '[', '{'},      {VK_OEM_6, ']', '}'},
        {VK_OEM_5, '\\', '|'},     {VK_OEM_3, '`', '~'},
    };
    for (const auto& k : kOemKeys) {
        if (consume_edge(k.vk)) {
            push_char(shift ? k.shifted : k.normal);
        }
    }
}

std::int32_t Textbox::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                           const InputState& input, float delta_time) {
    constexpr std::int32_t kLabelH = 16;
    const std::int32_t kBoxH = search_style_ ? 25 : 20;

    std::int32_t cur_y = pos.y;
    const std::string_view disp = display_label();
    if (!disp.empty()) {
        dl.add_text({pos.x + 1, cur_y + kLabelH / 2}, render::Color4u8::from_abgr(0xFFD2D2D2u),
                    disp, render::TextAlign::center_y);
        const std::int32_t label_w = dl.calc_text_size(disp).x;
        draw_badges({pos.x + 1 + label_w, cur_y + kLabelH / 2}, kLabelH, dl, input, delta_time);
        cur_y += kLabelH + 1;
    }

    const Point2i box_pos{pos.x, cur_y};
    const Point2i box_size{width, kBoxH};
    bounds_ = {box_pos.x, box_pos.y, box_size.x, box_size.y};

    const bool can_interact = input.input_allowed() && !input.active_popup();
    const bool hovered = input.is_mouse_in_rect(box_pos, box_size);
    if (hovered && can_interact) {
        input.set_cursor(CursorType::text);
    }
    if (input.input_allowed() && input.is_key_pressed(kButtonMouseLeft)) {
        if (hovered && !input.active_popup()) {
            set_focused(true);
            all_selected_ = false;
        } else {
            focused_ = false;
            all_selected_ = false;
        }
    }

    if (focused_ && input.input_allowed()) {
        input.set_capturing_keyboard(true);
        handle_keyboard_input(delta_time);
    }

    const float hover_step = ((hovered && can_interact) || focused_) ? (delta_time * 6.0f)
                                                                     : -(delta_time * 6.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + hover_step, 0.0f, 1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    // Search style uses #1D1D1D outer + #222222 inner; regular uses #292929<->#3C3C3C + #1D1D1D (0x4045C760)
    const auto border_col = search_style_
                                ? render::Color4u8::from_abgr(0xFF1D1D1Du)
                                : render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                                     render::Color4u8::from_abgr(0xFF3C3C3Cu),
                                                     hover_t);
    const auto inner_col = search_style_ ? render::Color4u8::from_abgr(0xFF222222u)
                                         : render::Color4u8::from_abgr(0xFF1D1D1Du);
    dl.add_filled_rounded_rect(box_pos, box_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({box_pos.x + 1, box_pos.y + 1}, {box_size.x - 2, box_size.y - 2},
                               inner_col, 2.0f);

    if (search_style_) {
        const auto icon_col =
            focused_ ? kAccent
                     : render::color_lerp(render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                          render::Color4u8::from_abgr(0xFFBEBEBEu), hover_t);
        dl.add_search_icon({box_pos.x + 13, box_pos.y + kBoxH / 2 - 1}, 4.0f, icon_col);
    }

    const std::int32_t text_pad = search_style_ ? 24 : 6;
    const std::int32_t avail_w = std::max(0, box_size.x - text_pad - 6);
    dl.push_clip_rect({box_pos.x + text_pad - 2, box_pos.y + 1},
                      {std::max(0, box_size.x - text_pad - 4), box_size.y - 2}, true);

    std::int32_t cursor_x = box_pos.x + text_pad;
    if (text_.empty()) {
        dl.add_text({box_pos.x + text_pad, box_pos.y + kBoxH / 2},
                    render::Color4u8::from_abgr(0xFF5A5A5Au), placeholder_,
                    render::TextAlign::center_y);
    } else {
        const Point2i text_sz = dl.calc_text_size(text_);
        const std::int32_t scroll_x = std::max(0, text_sz.x - avail_w);
        const std::int32_t text_x = box_pos.x + text_pad - scroll_x;
        if (all_selected_) {
            dl.add_filled_rect({text_x - 2, box_pos.y + 1}, {text_sz.x + 6, kBoxH - 2},
                               render::Color4u8{kAccent.r, kAccent.g, kAccent.b, 40});
        }
        const auto txt_col = focused_ ? render::Color4u8::from_abgr(0xFFD2D2D2u)
                                      : render::Color4u8::from_abgr(0xFF7F7F7Fu);
        dl.add_text({text_x, box_pos.y + kBoxH / 2}, txt_col, text_,
                    render::TextAlign::center_y);
        cursor_x = text_x + text_sz.x + 1;
    }

    if (focused_) {
        cursor_timer_ += delta_time;
        if (cursor_timer_ >= 1.0f) {
            cursor_timer_ -= std::floor(cursor_timer_);
        }
        if (cursor_timer_ < 0.55f) {
            dl.add_filled_rect({cursor_x, box_pos.y + 4}, {1, kBoxH - 8}, kAccent);
        }
    }

    dl.pop_clip_rect();

    return (label_.empty() ? 0 : (kLabelH + 1)) + kBoxH + 8;
}

// -----------------------------------------------------------------------------
// ColorPicker (reconstructed from sub_40436510)
// -----------------------------------------------------------------------------

ColorPicker::ColorPicker(std::string label, render::Color4u8 default_color,
                         bool show_alpha) noexcept
    : label_(std::move(label)), color_(default_color), color2_(default_color),
      default_color_(default_color),
      rainbow_alpha_(show_alpha ? static_cast<float>(default_color.a) / 255.0f : 1.0f),
      show_alpha_(show_alpha) {
    sync_hsv_from_color();
}

render::Color4u8& ColorPicker::active_editable_color() noexcept {
    return (mode_ == Mode::pulse && active_pulse_color_ == 1) ? color2_ : color_;
}

const render::Color4u8& ColorPicker::active_editable_color() const noexcept {
    return (mode_ == Mode::pulse && active_pulse_color_ == 1) ? color2_ : color_;
}

void ColorPicker::set_color(render::Color4u8 col) noexcept {
    color_ = col;
    if (!show_alpha_) {
        color_.a = 255;
    }
    rainbow_alpha_ = show_alpha_ ? static_cast<float>(color_.a) / 255.0f : 1.0f;
    sync_hsv_from_color();
}

void ColorPicker::set_color2(render::Color4u8 col) noexcept {
    color2_ = col;
    if (!show_alpha_) {
        color2_.a = 255;
    }
    sync_hsv_from_color();
}

void ColorPicker::reset_to_default() noexcept {
    color_ = default_color_;
    color2_ = default_color_;
    mode_ = Mode::solid;
    active_pulse_color_ = 0;
    rainbow_speed_ = 0.5f;
    rainbow_sat_ = 1.0f;
    rainbow_val_ = 1.0f;
    rainbow_alpha_ = show_alpha_ ? static_cast<float>(default_color_.a) / 255.0f : 1.0f;
    pulse_speed_ = 0.5f;
    sync_hsv_from_color();
}

void ColorPicker::set_mode(Mode m) noexcept {
    mode_ = m;
    drag_ = DragTarget::none;
    sync_hsv_from_color();
}

void ColorPicker::set_rainbow_params(float speed, float sat, float val, float alpha) noexcept {
    rainbow_speed_ = std::clamp(speed, 0.0f, 1.0f);
    rainbow_sat_ = std::clamp(sat, 0.0f, 1.0f);
    rainbow_val_ = std::clamp(val, 0.0f, 1.0f);
    rainbow_alpha_ = show_alpha_ ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
}

void ColorPicker::set_pulse_speed(float speed) noexcept {
    pulse_speed_ = std::clamp(speed, 0.0f, 1.0f);
}

void ColorPicker::set_open(bool state) noexcept {
    open_ = state;
    if (!open_) {
        drag_ = DragTarget::none;
        hex_editing_ = false;
        picking_color_ = false;
    }
}

void ColorPicker::reset_focus(bool recursive) noexcept {
    open_ = false;
    open_alpha_ = 0.0f;
    drag_ = DragTarget::none;
    hex_editing_ = false;
    picking_color_ = false;
    Element::reset_focus(recursive);
}

render::Color4u8 ColorPicker::animated_color(const InputState& input) const noexcept {
    if (mode_ == Mode::rainbow) {
        const float speed = std::max(0.01f, rainbow_speed_);
        const float hue = std::fmod(input.current_time() * speed, 1.0f);
        return hsva_to_color(hue, rainbow_sat_, rainbow_val_,
                             show_alpha_ ? rainbow_alpha_ : 1.0f);
    }
    if (mode_ == Mode::pulse) {
        const float speed = 0.5f + std::max(0.01f, pulse_speed_) * 6.0f;
        const float wave = 0.5f * (1.0f + std::sin(input.current_time() * speed));
        return render::color_lerp(color_, color2_, wave);
    }
    return color_;
}

void ColorPicker::sync_hsv_from_color() noexcept {
    const render::Color4u8& src = active_editable_color();
    const float rf = static_cast<float>(src.r) / 255.0f;
    const float gf = static_cast<float>(src.g) / 255.0f;
    const float bf = static_cast<float>(src.b) / 255.0f;
    a_ = static_cast<float>(src.a) / 255.0f;

    const float max_c = std::max({rf, gf, bf});
    const float min_c = std::min({rf, gf, bf});
    const float delta = max_c - min_c;

    v_ = max_c;
    s_ = (max_c > 0.0f) ? (delta / max_c) : 0.0f;

    if (delta > 1e-6f) {
        if (max_c == rf) {
            h_ = (gf - bf) / delta + (gf < bf ? 6.0f : 0.0f);
        } else if (max_c == gf) {
            h_ = (bf - rf) / delta + 2.0f;
        } else {
            h_ = (rf - gf) / delta + 4.0f;
        }
        h_ /= 6.0f;
    }
}

void ColorPicker::sync_color_from_hsv() noexcept {
    active_editable_color() = hsva_to_color(h_, s_, v_, show_alpha_ ? a_ : 1.0f);
}

void ColorPicker::begin_hex_edit() noexcept {
    const render::Color4u8 cur = active_editable_color();
    char buf[16]{};
    if (show_alpha_) {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", cur.r, cur.g, cur.b, cur.a);
    } else {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", cur.r, cur.g, cur.b);
    }
    hex_input_ = buf;
    hex_editing_ = true;
    for (int vk = 0; vk < 256; ++vk) {
        prev_hex_keys_[static_cast<std::size_t>(vk)] = is_vk_down(vk);
    }
}

void ColorPicker::commit_hex_edit() noexcept {
    render::Color4u8 parsed{};
    if (try_parse_hex_color(hex_input_, parsed, show_alpha_)) {
        if (mode_ == Mode::rainbow) {
            mode_ = Mode::solid;
        }
        active_editable_color() = parsed;
        sync_hsv_from_color();
    }
    hex_editing_ = false;
}

void ColorPicker::handle_hex_keyboard() noexcept {
    auto consume_edge = [this](int vk) noexcept -> bool {
        const bool down = is_vk_down(vk);
        const auto idx = static_cast<std::size_t>(vk);
        const bool pressed = down && !prev_hex_keys_[idx];
        prev_hex_keys_[idx] = down;
        return pressed;
    };

    if (consume_edge(VK_RETURN)) {
        commit_hex_edit();
        return;
    }
    if (consume_edge(VK_ESCAPE)) {
        hex_editing_ = false;
        return;
    }

    const std::size_t max_len = show_alpha_ ? 9u : 7u;
    if (is_vk_down(VK_CONTROL)) {
        if (consume_edge('C')) {
            copy_text_to_clipboard(hex_input_);
            return;
        }
        if (consume_edge('V')) {
            const std::string clip = read_text_from_clipboard();
            std::string cleaned = "#";
            for (char c : clip) {
                if (cleaned.size() >= max_len) break;
                if (std::isxdigit(static_cast<unsigned char>(c))) {
                    cleaned.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
                }
            }
            hex_input_ = std::move(cleaned);
            return;
        }
    }

    if (consume_edge(VK_BACK) && hex_input_.size() > 1) {
        hex_input_.pop_back();
    }
    auto push_hex = [&](char c) {
        if (hex_input_.empty()) {
            hex_input_ = "#";
        }
        if (hex_input_.size() < max_len) {
            hex_input_.push_back(c);
        }
    };
    for (int vk = '0'; vk <= '9'; ++vk) {
        if (consume_edge(vk)) push_hex(static_cast<char>(vk));
    }
    for (int vk = VK_NUMPAD0; vk <= VK_NUMPAD9; ++vk) {
        if (consume_edge(vk)) push_hex(static_cast<char>('0' + (vk - VK_NUMPAD0)));
    }
    for (int vk = 'A'; vk <= 'F'; ++vk) {
        if (consume_edge(vk)) push_hex(static_cast<char>(vk));
    }
}

Point2i ColorPicker::inline_size(const render::DrawListWrapper& /*dl*/) const noexcept {
    return {24, 14};
}

void ColorPicker::draw_inline(Point2i pos, std::int32_t row_h, const render::DrawListWrapper& dl,
                              const InputState& input, float delta_time) {
    constexpr std::int32_t kSwatchW = 24;
    constexpr std::int32_t kSwatchH = 12;
    const Point2i swatch_pos{pos.x, pos.y + (row_h - kSwatchH) / 2};
    bounds_ = {swatch_pos.x, swatch_pos.y, kSwatchW, kSwatchH};
    popup_anchor_ = {swatch_pos.x + kSwatchW - 180, swatch_pos.y};
    swatch_rect_pos_ = swatch_pos;
    row_width_ = 180;
    draw_swatch(swatch_pos, false, dl, input, delta_time);
}

std::int32_t ColorPicker::draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                               const InputState& input, float delta_time) {
    constexpr std::int32_t kRowH = 16;
    constexpr std::int32_t kSwatchW = 24;
    constexpr std::int32_t kSwatchH = 12;

    const Point2i swatch_pos{pos.x + width - kSwatchW, pos.y + (kRowH - kSwatchH) / 2};
    bounds_ = {swatch_pos.x, swatch_pos.y, kSwatchW, kSwatchH};
    popup_anchor_ = pos;
    swatch_rect_pos_ = swatch_pos;
    row_width_ = width;

    const bool row_hovered = input.is_mouse_in_rect(pos, {width, kRowH});
    draw_swatch(swatch_pos, row_hovered, dl, input, delta_time);

    const float hover_t = ease_inout_sine(hover_alpha_);
    const auto text_col =
        open_ ? render::Color4u8::from_abgr(0xFFD2D2D2u)
              : render::color_lerp(render::Color4u8::from_abgr(0xFFBEBEBEu),
                                   render::Color4u8::from_abgr(0xFFD2D2D2u), hover_t);
    const std::string_view disp = display_label();
    if (!disp.empty()) {
        dl.add_text({pos.x + 1, pos.y + kRowH / 2}, text_col, disp,
                    render::TextAlign::center_y);
        const std::int32_t label_w = dl.calc_text_size(disp).x;
        draw_badges({pos.x + 1 + label_w, pos.y}, kRowH, dl, input, delta_time);
    }

    return kRowH + 8;
}

void ColorPicker::draw_swatch(Point2i swatch_pos, bool row_hovered,
                              const render::DrawListWrapper& dl,
                              const InputState& input, float delta_time) {
    constexpr std::int32_t kSwatchW = 24;
    constexpr std::int32_t kSwatchH = 12;
    const Point2i swatch_size{kSwatchW, kSwatchH};

    const bool can_interact =
        input.input_allowed() && (!input.active_popup() || input.active_popup() == this);
    const bool swatch_hovered = input.is_mouse_in_rect(swatch_pos, swatch_size);
    swatch_hovered_ = swatch_hovered && can_interact;
    if (swatch_hovered_) {
        input.set_cursor(CursorType::hand);
    }

    if (can_interact && swatch_hovered && input.is_key_pressed(kButtonMouseRight)) {
        open_ = !open_;
        drag_ = DragTarget::none;
        if (!open_) {
            hex_editing_ = false;
            if (picking_color_) {
                picking_color_ = false;
                input.set_picking_color_owner(nullptr);
            }
        }
        input.set_active_popup(open_ ? this : nullptr);
    }

    const float hover_step =
        ((row_hovered && can_interact) || swatch_hovered || open_) ? (delta_time * 6.0f)
                                                                  : -(delta_time * 6.0f);
    hover_alpha_ = std::clamp(hover_alpha_ + hover_step, 0.0f, 1.0f);
    open_alpha_ = std::clamp(open_alpha_ + (open_ ? delta_time * 6.0f : -delta_time * 6.0f), 0.0f,
                             1.0f);
    const float hover_t = ease_inout_sine(hover_alpha_);

    const auto border_col = render::color_lerp(render::Color4u8::from_abgr(0xFF292929u),
                                               render::Color4u8::from_abgr(0xFF3C3C3Cu), hover_t);
    dl.add_filled_rounded_rect(swatch_pos, swatch_size, border_col, 2.0f);
    dl.add_filled_rounded_rect({swatch_pos.x + 1, swatch_pos.y + 1},
                               {swatch_size.x - 2, swatch_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);

    const render::Color4u8 disp = animated_color(input);
    if (disp.a < 255) {
        draw_checkerboard(dl, {swatch_pos.x + 2, swatch_pos.y + 2},
                          {swatch_size.x - 4, swatch_size.y - 4}, 4);
    }
    const render::Color4u8 grad_top{disp.r, disp.g, disp.b, disp.a};
    const render::Color4u8 grad_bot{disp.r, disp.g, disp.b,
                                    static_cast<std::uint8_t>(std::min<int>(disp.a, 150))};
    dl.add_gradient_rect({swatch_pos.x + 2, swatch_pos.y + 2},
                         {swatch_size.x - 4, swatch_size.y - 4}, grad_top, grad_bot, false);
    dl.add_outlined_rect(swatch_pos, swatch_size, border_col, 2.0f, 0);
    dl.add_outlined_rect({swatch_pos.x + 1, swatch_pos.y + 1},
                         {swatch_size.x - 2, swatch_size.y - 2},
                         render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f, 0);

    // Floating name badge above inline swatch rendered unclipped by MenuWindow (0x40436510:408..450)
    const std::string_view disp_name = display_label();
    if (swatch_hovered_ && !open_ && !disp_name.empty()) {
        input.submit_hover_badge(swatch_pos, swatch_size, disp_name);
    }

    if (open_) {
        input.set_active_popup(this);
    }
}

void ColorPicker::draw_overlay(const render::DrawListWrapper& dl, const InputState& input) {
    if (!open_) {
        hex_editing_ = false;
        if (picking_color_) {
            picking_color_ = false;
            if (input.picking_color_owner() == this) {
                input.set_picking_color_owner(nullptr);
            }
        }
        return;
    }

    bool suppress_click_this_frame = false;
    if (picking_color_) {
        std::uint8_t pr = 0;
        std::uint8_t pg = 0;
        std::uint8_t pb = 0;
        bool pick_cancelled = false;
        if (input.consume_picked_color(this, pr, pg, pb, pick_cancelled)) {
            if (!pick_cancelled) {
                if (mode_ == Mode::rainbow) {
                    mode_ = Mode::solid;
                }
                render::Color4u8& target = active_editable_color();
                target.r = pr;
                target.g = pg;
                target.b = pb;
                sync_hsv_from_color();
            }
            picking_color_ = false;
            input.set_picking_color_owner(nullptr);
            suppress_click_this_frame = true;
        } else if (input.is_key_pressed(kButtonEscape) ||
                   input.is_key_pressed(kButtonMouseRight)) {
            picking_color_ = false;
            input.set_picking_color_owner(nullptr);
            suppress_click_this_frame = true;
        } else {
            input.set_cursor(CursorType::hand);
        }
    }

    if (hex_editing_) {
        input.set_capturing_keyboard(true);
        handle_hex_keyboard();
    }

    constexpr std::int32_t kSwatchW = 24;
    constexpr std::int32_t kSwatchH = 12;
    const Point2i swatch_pos = swatch_rect_pos_;

    const std::int32_t popup_w = std::max(188, std::min(row_width_, 196));
    constexpr std::int32_t kPad = 6;
    constexpr std::int32_t kGap = 4;
    constexpr std::int32_t kTabH = 22;
    constexpr std::int32_t kSvH = 114;
    constexpr std::int32_t kBarH = 12;
    constexpr std::int32_t kRowH = 18;

    const std::int32_t footer_h = kRowH + kGap + kRowH;
    std::int32_t body_h = 0;
    if (mode_ == Mode::rainbow) {
        body_h = (show_alpha_ ? (kBarH + kGap) : 0) + (kRowH * 3 + kGap * 2);
    } else if (mode_ == Mode::pulse) {
        body_h = kRowH + kGap + kSvH + kGap + kBarH +
                 (show_alpha_ ? (kGap + kBarH) : 0) + kGap + footer_h + kGap + kRowH;
    } else {
        body_h = kSvH + kGap + kBarH + (show_alpha_ ? (kGap + kBarH) : 0) + kGap + footer_h;
    }

    const std::int32_t popup_h = kTabH + 1 + kPad + body_h + kPad;
    const Point2i popup_pos{std::max<std::int32_t>(4, swatch_pos.x + kSwatchW - popup_w),
                            swatch_pos.y + kSwatchH + 4};
    const Point2i popup_size{popup_w, popup_h};

    const std::int32_t content_x = popup_pos.x + kPad;
    const std::int32_t content_w = popup_w - kPad * 2;
    const std::int32_t content_y = popup_pos.y + kTabH + 1 + kPad;
    const std::int32_t half_w = (content_w - kGap) / 2;
    const std::int32_t right_x = content_x + half_w + kGap;
    const std::int32_t right_w = content_w - half_w - kGap;

    // Pulse Color 1 / Color 2 buttons
    const Point2i c1_pos{content_x, content_y};
    const Point2i c1_size{half_w, kRowH};
    const Point2i c2_pos{right_x, content_y};
    const Point2i c2_size{right_w, kRowH};

    // SV + horizontal Hue + optional Alpha + footer rects (Solid / Pulse)
    const std::int32_t picker_y =
        (mode_ == Mode::pulse) ? (content_y + kRowH + kGap) : content_y;
    const Point2i sv_pos{content_x, picker_y};
    const Point2i sv_size{content_w, kSvH};
    const Point2i hue_pos{content_x, sv_pos.y + kSvH + kGap};
    const Point2i hue_size{content_w, kBarH};
    const Point2i solid_alpha_pos{content_x, hue_pos.y + kBarH + kGap};
    const Point2i solid_alpha_size{content_w, kBarH};
    const std::int32_t footer_y =
        (show_alpha_ ? (solid_alpha_pos.y + kBarH) : (hue_pos.y + kBarH)) + kGap;

    // Footer row 1: HEX (left) | Copy | Apply (right); row 2: Reset (left) | Pick (right)
    const Point2i hex_pos{content_x, footer_y};
    const Point2i hex_size{half_w, kRowH};
    const std::int32_t copy_w = (right_w - 2) / 2;
    const Point2i copy_pos{right_x, footer_y};
    const Point2i copy_size{copy_w, kRowH};
    const Point2i apply_pos{right_x + copy_w + 2, footer_y};
    const Point2i apply_size{right_w - copy_w - 2, kRowH};

    const std::int32_t footer_y2 = footer_y + kRowH + kGap;
    const Point2i reset_pos{content_x, footer_y2};
    const Point2i reset_size{half_w, kRowH};
    const Point2i pick_pos{right_x, footer_y2};
    const Point2i pick_size{right_w, kRowH};

    // Pulse Speed split slider (below Reset | Pick)
    const Point2i p_speed_pos{content_x, footer_y2 + kRowH + kGap};
    const Point2i row_size{content_w, kRowH};

    // Rainbow optional Alpha + Speed / Saturation / Value split sliders (0x404396F0:76..86)
    const Point2i r_alpha_pos{content_x, content_y};
    const std::int32_t r_sliders_y =
        content_y + (show_alpha_ ? (kBarH + kGap) : 0);
    const Point2i r_speed_pos{content_x, r_sliders_y};
    const Point2i r_sat_pos{content_x, r_speed_pos.y + kRowH + kGap};
    const Point2i r_val_pos{content_x, r_sat_pos.y + kRowH + kGap};

    auto close_popup = [&]() {
        if (hex_editing_) {
            commit_hex_edit();
        }
        picking_color_ = false;
        input.set_picking_color_owner(nullptr);
        open_ = false;
        drag_ = DragTarget::none;
        input.set_active_popup(nullptr);
    };

    if (!suppress_click_this_frame && !picking_color_ &&
        input.is_key_pressed(kButtonMouseRight) &&
        !input.is_mouse_in_rect(popup_pos, popup_size) &&
        !input.is_mouse_in_rect(swatch_pos, {kSwatchW, kSwatchH})) {
        close_popup();
        return;
    }

    if (!suppress_click_this_frame && input.is_key_pressed(kButtonMouseLeft)) {
        const bool clicked_hex =
            (mode_ != Mode::rainbow) && input.is_mouse_in_rect(hex_pos, hex_size);
        if (hex_editing_ && !clicked_hex) {
            commit_hex_edit();
        }
        if (clicked_hex) {
            if (picking_color_) {
                picking_color_ = false;
                input.set_picking_color_owner(nullptr);
            }
            if (!hex_editing_) {
                begin_hex_edit();
            }
        } else if (mode_ != Mode::rainbow && input.is_mouse_in_rect(pick_pos, pick_size)) {
            picking_color_ = !picking_color_;
            input.set_picking_color_owner(picking_color_ ? this : nullptr);
        } else if (!picking_color_) {
            if (input.is_mouse_in_rect({popup_pos.x + 1, popup_pos.y + 1}, {popup_w - 2, kTabH})) {
                const std::int32_t tab_w = (popup_w - 2) / 3;
                const std::int32_t rel_x = input.mouse_pos().x - (popup_pos.x + 1);
                const int tab_idx = std::clamp(rel_x / std::max(1, tab_w), 0, 2);
                set_mode(static_cast<Mode>(tab_idx));
            } else if (mode_ == Mode::pulse && input.is_mouse_in_rect(c1_pos, c1_size)) {
                if (active_pulse_color_ != 0) {
                    active_pulse_color_ = 0;
                    sync_hsv_from_color();
                }
            } else if (mode_ == Mode::pulse && input.is_mouse_in_rect(c2_pos, c2_size)) {
                if (active_pulse_color_ != 1) {
                    active_pulse_color_ = 1;
                    sync_hsv_from_color();
                }
            } else if (mode_ != Mode::rainbow && input.is_mouse_in_rect(sv_pos, sv_size)) {
                drag_ = DragTarget::sv;
            } else if (mode_ != Mode::rainbow && input.is_mouse_in_rect(hue_pos, hue_size)) {
                drag_ = DragTarget::hue;
            } else if (mode_ != Mode::rainbow && show_alpha_ &&
                       input.is_mouse_in_rect(solid_alpha_pos, solid_alpha_size)) {
                drag_ = DragTarget::alpha;
            } else if (mode_ == Mode::pulse && input.is_mouse_in_rect(p_speed_pos, row_size)) {
                drag_ = DragTarget::pulse_speed;
            } else if (mode_ == Mode::rainbow && show_alpha_ &&
                       input.is_mouse_in_rect(r_alpha_pos, solid_alpha_size)) {
                drag_ = DragTarget::alpha;
            } else if (mode_ == Mode::rainbow && input.is_mouse_in_rect(r_speed_pos, row_size)) {
                drag_ = DragTarget::rainbow_speed;
            } else if (mode_ == Mode::rainbow && input.is_mouse_in_rect(r_sat_pos, row_size)) {
                drag_ = DragTarget::rainbow_sat;
            } else if (mode_ == Mode::rainbow && input.is_mouse_in_rect(r_val_pos, row_size)) {
                drag_ = DragTarget::rainbow_val;
            } else if (!input.is_mouse_in_rect(popup_pos, popup_size) &&
                       !input.is_mouse_in_rect(swatch_pos, {kSwatchW, kSwatchH})) {
                close_popup();
                return;
            }
        }
    }

    if (drag_ != DragTarget::none) {
        if (input.is_key_down(kButtonMouseLeft)) {
            const Point2i m = input.mouse_pos();
            auto norm_x = [&](Point2i rpos, Point2i rsz) noexcept -> float {
                return std::clamp(static_cast<float>(m.x - rpos.x) /
                                      static_cast<float>(std::max(1, rsz.x - 1)),
                                  0.0f, 1.0f);
            };
            auto norm_split_x = [&](Point2i rpos, Point2i rsz) noexcept -> float {
                const std::int32_t track_x = rpos.x + rsz.x / 2 + 3;
                const std::int32_t track_w = std::max(1, rsz.x - (rsz.x / 2 + 3) - 4);
                return std::clamp(static_cast<float>(m.x - (track_x + 2)) /
                                      static_cast<float>(track_w),
                                  0.0f, 1.0f);
            };
            if (drag_ == DragTarget::sv) {
                s_ = norm_x(sv_pos, sv_size);
                v_ = 1.0f - std::clamp(static_cast<float>(m.y - sv_pos.y) /
                                           static_cast<float>(std::max(1, sv_size.y - 1)),
                                       0.0f, 1.0f);
                sync_color_from_hsv();
            } else if (drag_ == DragTarget::hue) {
                h_ = std::clamp(norm_x(hue_pos, hue_size), 0.0f, 0.9999f);
                sync_color_from_hsv();
            } else if (drag_ == DragTarget::alpha) {
                if (mode_ == Mode::rainbow) {
                    rainbow_alpha_ = norm_x(r_alpha_pos, solid_alpha_size);
                } else {
                    a_ = norm_x(solid_alpha_pos, solid_alpha_size);
                    sync_color_from_hsv();
                }
            } else if (drag_ == DragTarget::rainbow_speed) {
                rainbow_speed_ = norm_split_x(r_speed_pos, row_size);
            } else if (drag_ == DragTarget::rainbow_sat) {
                rainbow_sat_ = norm_split_x(r_sat_pos, row_size);
            } else if (drag_ == DragTarget::rainbow_val) {
                rainbow_val_ = norm_split_x(r_val_pos, row_size);
            } else if (drag_ == DragTarget::pulse_speed) {
                pulse_speed_ = norm_split_x(p_speed_pos, row_size);
            }
        } else {
            drag_ = DragTarget::none;
        }
    }

    // Triple-layered popup shell (0x40436510:457..471)
    dl.add_filled_rounded_rect(popup_pos, popup_size,
                               render::Color4u8::from_abgr(0xFF292929u), 4.0f);
    dl.add_filled_rounded_rect({popup_pos.x + 1, popup_pos.y + 1},
                               {popup_size.x - 2, popup_size.y - 2},
                               render::Color4u8::from_abgr(0xFF1D1D1Du), 4.0f);
    dl.add_filled_rounded_rect({popup_pos.x + 2, popup_pos.y + 2},
                               {popup_size.x - 4, popup_size.y - 4},
                               render::Color4u8::from_abgr(0xFF222222u), 4.0f);

    // Top 3 tabs: Solid | Rainbow | Pulse (0x40436510:472..618)
    dl.add_filled_rect({popup_pos.x + 1, popup_pos.y + 1}, {popup_w - 2, kTabH},
                       render::Color4u8::from_abgr(0xFF1D1D1Du));
    static constexpr const char* kTabs[3] = {"Solid", "Rainbow", "Pulse"};
    const std::int32_t tab_base_w = (popup_w - 2) / 3;
    std::int32_t tx = popup_pos.x + 1;
    for (int t = 0; t < 3; ++t) {
        const std::int32_t tw =
            (t == 2) ? (popup_pos.x + popup_w - 1 - tx) : tab_base_w;
        const bool active = (static_cast<int>(mode_) == t);
        const bool hov = input.is_mouse_in_rect({tx, popup_pos.y + 1}, {tw, kTabH});
        if (hov) {
            input.set_cursor(CursorType::hand);
        }
        if (active) {
            dl.add_filled_rect({tx, popup_pos.y + 1}, {tw, kTabH},
                               render::Color4u8::from_abgr(0xFF222222u));
        }
        if (t < 2) {
            dl.add_filled_rect({tx + tw - 1, popup_pos.y + 1}, {1, kTabH},
                               render::Color4u8::from_abgr(0xFF2D2D2Du));
        }
        const auto tcol =
            active ? kAccent
                   : (hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                          : render::Color4u8::from_abgr(0xFF7F7F7Fu));
        dl.add_text({tx + tw / 2, popup_pos.y + 1 + kTabH / 2}, tcol, kTabs[t],
                    render::TextAlign::center);
        tx += tw;
    }
    dl.add_filled_rect({popup_pos.x + 1, popup_pos.y + 1 + kTabH}, {popup_w - 2, 1},
                       render::Color4u8::from_abgr(0xFF292929u));

    auto draw_split_bar = [&](Point2i bpos, Point2i bsize, float val, const char* fmt) {
        const std::int32_t half = bsize.x / 2;
        const std::int32_t track_x = bpos.x + half + 3;
        const std::int32_t track_w = bsize.x - (half + 3);
        const std::int32_t track_y = bpos.y + 5;
        const std::int32_t track_h = bsize.y - 10;
        const bool hov = input.is_mouse_in_rect(bpos, bsize);
        if (hov) {
            input.set_cursor(CursorType::hand);
        }
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), fmt, static_cast<int>(std::lround(val * 100.0f)));
        dl.add_text({bpos.x + (half - 2) / 2, bpos.y + bsize.y / 2},
                    hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                        : render::Color4u8::from_abgr(0xFF7F7F7Fu),
                    buf, render::TextAlign::center);
        dl.add_filled_rounded_rect({track_x, track_y}, {track_w, track_h},
                                   hov ? render::Color4u8::from_abgr(0xFF3C3C3Cu)
                                       : render::Color4u8::from_abgr(0xFF292929u),
                                   2.0f);
        dl.add_filled_rounded_rect({track_x + 1, track_y + 1}, {track_w - 2, track_h - 2},
                                   render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);
        const std::int32_t fill_w =
            static_cast<std::int32_t>(static_cast<float>(track_w - 4) * std::clamp(val, 0.0f, 1.0f));
        if (fill_w > 0) {
            dl.add_gradient_rect({track_x + 2, track_y + 2}, {fill_w, track_h - 4}, kAccent,
                                 {kAccent.r, kAccent.g, kAccent.b, 150}, false);
        }
    };

    auto draw_alpha_bar = [&](Point2i apos, Point2i asize, render::Color4u8 base_rgb, float alpha_val) {
        if (input.is_mouse_in_rect(apos, asize)) {
            input.set_cursor(CursorType::hand);
        }
        draw_checkerboard(dl, apos, asize, 4);
        const render::Color4u8 alpha_zero{base_rgb.r, base_rgb.g, base_rgb.b, 0};
        const render::Color4u8 alpha_full{base_rgb.r, base_rgb.g, base_rgb.b, 255};
        dl.add_gradient_rect(apos, asize, alpha_zero, alpha_full, true);
        dl.add_outlined_rect(apos, asize, render::Color4u8::from_abgr(0xFF171717u));
        const std::int32_t ax = std::clamp(
            apos.x + static_cast<std::int32_t>(std::clamp(alpha_val, 0.0f, 1.0f) *
                                               static_cast<float>(asize.x - 1)),
            apos.x + 2, apos.x + asize.x - 3);
        dl.add_outlined_rect({ax - 2, apos.y - 1}, {5, asize.y + 2},
                             render::Color4u8::from_abgr(0xFF292929u));
        dl.add_outlined_rect({ax - 1, apos.y}, {3, asize.y},
                             render::Color4u8::from_abgr(0xFF1D1D1Du));
    };

    if (mode_ == Mode::rainbow) {
        if (show_alpha_) {
            const render::Color4u8 cur = animated_color(input);
            draw_alpha_bar(r_alpha_pos, solid_alpha_size, cur, rainbow_alpha_);
        }
        draw_split_bar(r_speed_pos, row_size, rainbow_speed_, "Speed: %d%%");
        draw_split_bar(r_sat_pos, row_size, rainbow_sat_, "Saturation: %d%%");
        draw_split_bar(r_val_pos, row_size, rainbow_val_, "Value: %d%%");
        return;
    }

    if (mode_ == Mode::pulse) {
        static constexpr const char* kColorBtns[2] = {"Color 1", "Color 2"};
        const Point2i c_pos[2] = {c1_pos, c2_pos};
        const Point2i c_sz[2] = {c1_size, c2_size};
        const render::Color4u8 c_vals[2] = {color_, color2_};
        for (int i = 0; i < 2; ++i) {
            const bool active = (active_pulse_color_ == i);
            const bool hov = input.is_mouse_in_rect(c_pos[i], c_sz[i]);
            if (hov) {
                input.set_cursor(CursorType::hand);
            }
            dl.add_filled_rounded_rect(c_pos[i], c_sz[i],
                                       active ? render::Color4u8::from_abgr(0xFF3C3C3Cu)
                                              : render::Color4u8::from_abgr(0xFF292929u),
                                       2.0f);
            dl.add_filled_rounded_rect({c_pos[i].x + 1, c_pos[i].y + 1},
                                       {c_sz[i].x - 2, c_sz[i].y - 2},
                                       active ? render::Color4u8::from_abgr(0xFF222222u)
                                              : render::Color4u8::from_abgr(0xFF1A1A1Au),
                                       2.0f);
            dl.add_filled_rect({c_pos[i].x + 5, c_pos[i].y + 5}, {10, 8}, c_vals[i]);
            dl.add_outlined_rect({c_pos[i].x + 5, c_pos[i].y + 5}, {10, 8},
                                 render::Color4u8::from_abgr(0xFF171717u));
            const auto tcol =
                active ? render::Color4u8::from_abgr(0xFFD2D2D2u)
                       : (hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                              : render::Color4u8::from_abgr(0xFF7F7F7Fu));
            dl.add_text({c_pos[i].x + 18 + (c_sz[i].x - 20) / 2, c_pos[i].y + c_sz[i].y / 2},
                        tcol, kColorBtns[i], render::TextAlign::center);
        }
    }

    // SV square (0x40436510:935..1004)
    const render::Color4u8 pure_hue = hsva_to_color(h_, 1.0f, 1.0f, 1.0f);
    dl.add_gradient_rect(sv_pos, sv_size, render::Color4u8{255, 255, 255, 255}, pure_hue, true);
    dl.add_gradient_rect(sv_pos, sv_size, render::Color4u8{0, 0, 0, 0},
                         render::Color4u8{0, 0, 0, 255}, false);
    dl.add_outlined_rect(sv_pos, sv_size, render::Color4u8::from_abgr(0xFF171717u));

    const std::int32_t sv_cx = std::clamp(
        sv_pos.x + static_cast<std::int32_t>(s_ * static_cast<float>(sv_size.x - 1)),
        sv_pos.x + 2, sv_pos.x + sv_size.x - 3);
    const std::int32_t sv_cy = std::clamp(
        sv_pos.y + static_cast<std::int32_t>((1.0f - v_) * static_cast<float>(sv_size.y - 1)),
        sv_pos.y + 2, sv_pos.y + sv_size.y - 3);
    dl.add_outlined_rect({sv_cx - 3, sv_cy - 3}, {7, 7}, render::Color4u8{0, 0, 0, 255});
    dl.add_outlined_rect({sv_cx - 2, sv_cy - 2}, {5, 5}, render::Color4u8{255, 255, 255, 255});

    // Horizontal Hue rainbow bar (0x40436510:1012..1068)
    if (input.is_mouse_in_rect(hue_pos, hue_size)) {
        input.set_cursor(CursorType::hand);
    }
    static constexpr render::Color4u8 kHueStops[7] = {
        {255, 0, 0, 255}, {255, 255, 0, 255}, {0, 255, 0, 255}, {0, 255, 255, 255},
        {0, 0, 255, 255}, {255, 0, 255, 255}, {255, 0, 0, 255},
    };
    for (int i = 0; i < 6; ++i) {
        const std::int32_t x0 = hue_pos.x + (hue_size.x * i) / 6;
        const std::int32_t x1 = hue_pos.x + (hue_size.x * (i + 1)) / 6;
        dl.add_gradient_rect({x0, hue_pos.y}, {x1 - x0, hue_size.y}, kHueStops[i],
                             kHueStops[i + 1], true);
    }
    dl.add_outlined_rect(hue_pos, hue_size, render::Color4u8::from_abgr(0xFF171717u));
    const std::int32_t hue_x = std::clamp(
        hue_pos.x + static_cast<std::int32_t>(h_ * static_cast<float>(hue_size.x - 1)),
        hue_pos.x + 2, hue_pos.x + hue_size.x - 3);
    dl.add_outlined_rect({hue_x - 2, hue_pos.y - 1}, {5, hue_size.y + 2},
                         render::Color4u8::from_abgr(0xFF292929u));
    dl.add_outlined_rect({hue_x - 1, hue_pos.y}, {3, hue_size.y},
                         render::Color4u8::from_abgr(0xFF1D1D1Du));

    if (show_alpha_) {
        draw_alpha_bar(solid_alpha_pos, solid_alpha_size, active_editable_color(), a_);
    }

    // Row 1: HEX box (left) | Copy | Apply (right)
    const bool hex_hov = input.is_mouse_in_rect(hex_pos, hex_size);
    if (hex_hov && !picking_color_) {
        input.set_cursor(CursorType::text);
    }
    const auto hex_border = hex_editing_
                                ? kAccent
                                : (hex_hov ? render::Color4u8::from_abgr(0xFF3C3C3Cu)
                                           : render::Color4u8::from_abgr(0xFF292929u));
    dl.add_filled_rounded_rect(hex_pos, hex_size, render::Color4u8::from_abgr(0xFF1A1A1Au), 2.0f);
    dl.add_outlined_rect(hex_pos, hex_size, hex_border, 2.0f, 0);

    std::string hex_disp;
    if (hex_editing_) {
        hex_disp = hex_input_;
    } else {
        const render::Color4u8 cur = active_editable_color();
        char buf[16]{};
        if (show_alpha_) {
            std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", cur.r, cur.g, cur.b, cur.a);
        } else {
            std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", cur.r, cur.g, cur.b);
        }
        hex_disp = buf;
    }
    dl.push_clip_rect({hex_pos.x + 2, hex_pos.y + 1}, {hex_size.x - 4, hex_size.y - 2}, true);
    const auto hex_txt_col = hex_editing_ ? render::Color4u8::from_abgr(0xFFD2D2D2u)
                                          : (hex_hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                                     : render::Color4u8::from_abgr(0xFF7F7F7Fu));
    dl.add_text({hex_pos.x + hex_size.x / 2, hex_pos.y + kRowH / 2}, hex_txt_col, hex_disp,
                render::TextAlign::center);
    if (hex_editing_ && ((GetTickCount64() % 1000) < 550)) {
        const Point2i txt_sz = dl.calc_text_size(hex_disp);
        const std::int32_t cx = hex_pos.x + hex_size.x / 2 + txt_sz.x / 2 + 1;
        dl.add_filled_rect({cx, hex_pos.y + 4}, {1, kRowH - 8}, kAccent);
    }
    dl.pop_clip_rect();

    auto draw_action_btn = [&](Point2i bpos, Point2i bsize, const char* text,
                               bool active = false) -> bool {
        const bool hov = input.is_mouse_in_rect(bpos, bsize);
        if (hov) {
            input.set_cursor(CursorType::hand);
        }
        dl.add_filled_rounded_rect(bpos, bsize, render::Color4u8::from_abgr(0xFF1D1D1Du), 2.0f);
        dl.add_outlined_rect(bpos, bsize,
                             active ? kAccent
                                    : (hov ? render::Color4u8::from_abgr(0xFF3C3C3Cu)
                                           : render::Color4u8::from_abgr(0xFF292929u)),
                             2.0f, 0);
        dl.add_text({bpos.x + bsize.x / 2, bpos.y + bsize.y / 2},
                    active ? kAccent
                           : (hov ? render::Color4u8::from_abgr(0xFFBEBEBEu)
                                  : render::Color4u8::from_abgr(0xFF7F7F7Fu)),
                    text, render::TextAlign::center);
        return hov && !suppress_click_this_frame && !picking_color_ &&
               input.is_key_pressed(kButtonMouseLeft);
    };

    if (draw_action_btn(copy_pos, copy_size, "Copy")) {
        char hex_buf[16]{};
        const render::Color4u8 cur = active_editable_color();
        std::snprintf(hex_buf, sizeof(hex_buf), "#%02X%02X%02X%02X", cur.r, cur.g, cur.b, cur.a);
        copy_text_to_clipboard(hex_buf);
        input.trigger_toast({copy_pos.x + copy_size.x / 2, copy_pos.y}, "Copied!");
    }
    if (draw_action_btn(apply_pos, apply_size, "Apply")) {
        render::Color4u8 parsed{};
        if (try_parse_hex_color(read_text_from_clipboard(), parsed, show_alpha_)) {
            active_editable_color() = parsed;
            sync_hsv_from_color();
        }
    }
    if (draw_action_btn(reset_pos, reset_size, "Reset")) {
        reset_to_default();
        hex_editing_ = false;
    }
    draw_action_btn(pick_pos, pick_size, picking_color_ ? "Pick..." : "Pick", picking_color_);

    if (mode_ == Mode::pulse) {
        draw_split_bar(p_speed_pos, row_size, pulse_speed_, "Speed: %d%%");
    }
}

} // namespace primordial::ui
