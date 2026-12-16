#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace primordial::render {
struct Color4u8;
}

namespace primordial::ui {

struct Point2i {
    std::int32_t x{};
    std::int32_t y{};
};

struct Rect2i {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t w{};
    std::int32_t h{};
};

enum class CursorType : std::int32_t {
    arrow = 0,
    text = 1,
    resize_nwse = 2,
    hand = 3,
    reorder = 4,
    drag_cross = 5,
};

struct TooltipRequest {
    bool active{false};
    Point2i anchor{};
    std::vector<std::string> lines{};
    float alpha{0.0f};
};

struct ToastRequest {
    bool active{false};
    std::string text{};
    float timer{0.0f};
};

struct HoverBadgeRequest {
    bool active{false};
    Point2i pos{};
    Point2i size{};
    std::string text{};
};

// Reconstructed from sub_4052FEE9 calls in UI renderers: 0.5 * (1 + sin(pi * (t - 0.5)))
[[nodiscard]] float ease_inout_sine(float t) noexcept;

// Reconstructed from sub_404688A0 / sub_40468950 / sub_40468AF0.
// Uses CS:GO ButtonCode_t indices clamped to [0, 113] (e.g. 107 = MOUSE_LEFT, 79 = KEY_LALT).
class InputState {
public:
    static constexpr std::size_t kMaxButtons = 114;

    void set_key_state(std::int32_t button_code, std::int32_t state) noexcept;
    void end_frame() noexcept;
    void reset_keys() noexcept;
    [[nodiscard]] bool is_key_pressed(std::int32_t button_code) const noexcept;
    [[nodiscard]] bool is_key_down(std::int32_t button_code) const noexcept;

    void set_mouse_pos(Point2i pos) noexcept { mouse_pos_ = pos; }
    [[nodiscard]] Point2i mouse_pos() const noexcept { return mouse_pos_; }

    [[nodiscard]] bool is_mouse_in_rect(Point2i pos, Point2i size) const noexcept;

    void set_input_allowed(bool allowed) noexcept { input_allowed_ = allowed; }
    [[nodiscard]] bool input_allowed() const noexcept { return input_allowed_; }

    // Active popup focus (sub_40433930 / sub_403C7410)
    void set_active_popup(void* owner) const noexcept { active_popup_ = owner; }
    [[nodiscard]] void* active_popup() const noexcept { return active_popup_; }

    // Color eyedropper ("Pick") coordination between DX9 hook and ColorPicker
    void set_picking_color_owner(void* owner) const noexcept {
        picking_color_owner_ = owner;
        picked_color_ready_ = false;
        pick_cancelled_ = false;
    }
    [[nodiscard]] void* picking_color_owner() const noexcept { return picking_color_owner_; }
    void deliver_picked_color(std::uint8_t r, std::uint8_t g, std::uint8_t b) const noexcept;
    void cancel_color_pick() const noexcept;
    [[nodiscard]] bool consume_picked_color(void* owner, std::uint8_t& r, std::uint8_t& g,
                                            std::uint8_t& b, bool& cancelled) const noexcept;

    void set_capturing_keyboard(bool capturing) const noexcept { capturing_keyboard_ = capturing; }
    [[nodiscard]] bool is_capturing_keyboard() const noexcept { return capturing_keyboard_; }

    // Cursor icon (sub_40433910: dword_40CC9850)
    void set_cursor(CursorType cursor) const noexcept { cursor_ = cursor; }
    [[nodiscard]] CursorType cursor() const noexcept { return cursor_; }

    // Drag-reorder mode (sub_404318F0) and search mode (sub_40431900)
    void set_layout_drag_mode(bool enabled) const noexcept { layout_drag_mode_ = enabled; }
    [[nodiscard]] bool layout_drag_mode() const noexcept { return layout_drag_mode_; }
    void mark_layout_dirty() const noexcept { layout_dirty_ = true; }
    [[nodiscard]] bool consume_layout_dirty() const noexcept {
        const bool dirty = layout_dirty_;
        layout_dirty_ = false;
        return dirty;
    }

    void set_searching(bool searching) const noexcept { searching_ = searching; }
    [[nodiscard]] bool is_searching() const noexcept { return searching_; }

    void advance_time(float delta_time) const noexcept { time_ += delta_time; }
    [[nodiscard]] float current_time() const noexcept { return time_; }

    void set_wheel_delta(float delta) const noexcept { wheel_delta_ = delta; }
    [[nodiscard]] float wheel_delta() const noexcept { return wheel_delta_; }

    // Tooltip [?], warning [!], and toast ("Copied!") overlay channels
    void clear_frame_overlays() const noexcept;
    void submit_tooltip(Point2i anchor, const std::vector<std::string>& lines,
                        float alpha) const noexcept;
    void submit_warning(Point2i anchor, const std::vector<std::string>& lines,
                        float alpha) const noexcept;
    void trigger_toast(Point2i anchor, std::string text) const noexcept;
    void submit_hover_badge(Point2i pos, Point2i size, std::string_view text) const noexcept;

    [[nodiscard]] const TooltipRequest& tooltip() const noexcept { return tooltip_; }
    [[nodiscard]] const TooltipRequest& warning() const noexcept { return warning_; }
    [[nodiscard]] const ToastRequest& toast() const noexcept { return toast_; }
    [[nodiscard]] Point2i toast_anchor() const noexcept { return toast_anchor_; }
    [[nodiscard]] const HoverBadgeRequest& hover_badge() const noexcept { return hover_badge_; }
    void step_toast(float delta_time) const noexcept;

private:
    std::array<std::int32_t, kMaxButtons> key_states_{};
    Point2i mouse_pos_{};
    bool input_allowed_{false};
    mutable void* active_popup_{nullptr};
    mutable void* picking_color_owner_{nullptr};
    mutable bool picked_color_ready_{false};
    mutable bool pick_cancelled_{false};
    mutable std::uint8_t picked_r_{255};
    mutable std::uint8_t picked_g_{255};
    mutable std::uint8_t picked_b_{255};
    mutable bool capturing_keyboard_{false};
    mutable CursorType cursor_{CursorType::arrow};
    mutable bool layout_drag_mode_{false};
    mutable bool layout_dirty_{false};
    mutable bool searching_{false};
    mutable float time_{0.0f};
    mutable float wheel_delta_{0.0f};
    mutable TooltipRequest tooltip_{};
    mutable TooltipRequest warning_{};
    mutable ToastRequest toast_{};
    mutable Point2i toast_anchor_{};
    mutable HoverBadgeRequest hover_badge_{};
};

[[nodiscard]] render::Color4u8 accent_color() noexcept;
void set_accent_color(render::Color4u8 col) noexcept;

} // namespace primordial::ui
