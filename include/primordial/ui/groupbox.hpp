#pragma once

#include "primordial/ui/checkbox.hpp"
#include "primordial/ui/input.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace primordial::render {
class DrawListWrapper;
}

namespace primordial::ui {

// Groupbox / container interface consumed by MenuSubtab::draw (0x40458020),
// also usable as a nested child panel inside another Groupbox ([+0x178] == 1).
class Groupbox : public Element {
public:
    explicit Groupbox(std::string title, bool nested = false, std::int32_t width = 220) noexcept
        : title_(std::move(title)), nested_(nested), width_(width) {}
    ~Groupbox() override = default;

    [[nodiscard]] bool is_nested() const noexcept { return nested_; }
    void set_nested(bool nested) noexcept { nested_ = nested; }
    void set_width(std::int32_t width) noexcept { width_ = width; } // sub_404426C0

    [[nodiscard]] const std::string& title() const noexcept { return title_; }
    [[nodiscard]] const std::string& search_title() const noexcept { return search_title_; }
    void set_search_title(std::string title) { search_title_ = std::move(title); }
    [[nodiscard]] std::string_view label() const noexcept override { return title_; }
    [[nodiscard]] bool is_visible() const noexcept override;
    [[nodiscard]] bool is_group_container() const noexcept override { return true; }
    [[nodiscard]] const std::vector<Element*>& elements() const noexcept { return elements_; }
    void add_element(Element* elem);
    void clear_elements() noexcept { elements_.clear(); }

    std::int32_t draw(Point2i pos, std::int32_t width, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time = 1.0f / 60.0f) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override;
    std::int32_t calc_layout(float delta_time, bool layout_drag_mode) noexcept;
    virtual void draw(Point2i& column_cursor, const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time = 1.0f / 60.0f);
    void reset_focus(bool recursive) noexcept override;
    virtual void update_input(bool blocked);

    [[nodiscard]] bool is_dragging_group() const noexcept { return dragging_group_; }
    [[nodiscard]] Point2i drag_pos() const noexcept { return drag_pos_; }
    [[nodiscard]] std::int32_t last_height() const noexcept { return last_height_; }
    [[nodiscard]] std::int32_t header_height() const noexcept { return nested_ ? 24 : 28; }
    [[nodiscard]] Point2i last_pos() const noexcept { return last_pos_; }
    [[nodiscard]] std::int32_t width() const noexcept { return width_; }
    void draw_drag_ghost(const render::DrawListWrapper& dl, const InputState& input) const;

private:
    struct LayoutMetrics {
        bool group_matched{false};
        bool has_visible_elem{false};
        Element* first_vis{nullptr};
        std::int32_t full_height{0};
        std::int32_t box_height{0};
    };
    [[nodiscard]] LayoutMetrics compute_metrics() const noexcept;

    std::string title_;
    std::string search_title_;
    bool nested_{false};
    std::int32_t width_{220};
    std::int32_t last_height_{0};
    Point2i last_pos_{};
    float open_progress_{1.0f};
    float drag_hover_{0.75f};
    bool layout_stepped_{false};
    bool dragging_group_{false};
    Point2i drag_pos_{};
    Point2i drag_mouse_{};
    std::vector<Element*> elements_;
};

} // namespace primordial::ui
