#pragma once

#include "primordial/ui/input.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace primordial::render {
class DrawListWrapper;
}

namespace primordial::ui {

struct WarningEntry {
    std::function<bool()> condition;
    std::vector<std::string> lines;
};

[[nodiscard]] inline constexpr std::string_view strip_hash_suffix(
    std::string_view text) noexcept {
    const std::size_t pos = text.rfind('#');
    return (pos == std::string_view::npos) ? text : text.substr(0, pos);
}

// Base element layout reconstructed from sub_404422B0 and ui_checkbox_ctor (0x401393e0).
class Element {
public:
    virtual ~Element() = default;
    virtual void reset_focus(bool recursive) noexcept;
    virtual std::int32_t draw(Point2i pos, std::int32_t width,
                              const render::DrawListWrapper& dl,
                              const InputState& input, float delta_time) = 0;
    [[nodiscard]] virtual std::int32_t calc_height() const noexcept = 0;
    virtual void draw_overlay(const render::DrawListWrapper& /*dl*/,
                              const InputState& /*input*/) {}
    [[nodiscard]] virtual std::string_view label() const noexcept { return {}; }
    [[nodiscard]] std::string_view display_label() const noexcept {
        return strip_hash_suffix(label());
    }
    [[nodiscard]] virtual std::string_view text_value() const noexcept { return {}; }
    virtual void clear_text() noexcept {}
    [[nodiscard]] virtual bool is_visible() const noexcept;
    [[nodiscard]] bool base_visible() const noexcept { return visible_; }
    void set_visible(bool visible) noexcept { visible_ = visible; }
    [[nodiscard]] bool is_indented() const noexcept { return indented_; }
    void set_indented(bool indented) noexcept { indented_ = indented; }

    void set_desc(std::vector<std::string> lines) { desc_lines_ = std::move(lines); }
    void set_desc_text(std::string_view text);
    void add_warning(std::function<bool()> condition, std::vector<std::string> lines);
    [[nodiscard]] const std::vector<std::string>& desc_lines() const noexcept {
        return desc_lines_;
    }

    [[nodiscard]] virtual bool is_top_flush() const noexcept { return false; }
    [[nodiscard]] virtual bool is_group_container() const noexcept { return false; }
    [[nodiscard]] virtual bool is_off_keybind() const noexcept { return false; }

    [[nodiscard]] virtual Point2i inline_size(const render::DrawListWrapper& /*dl*/) const noexcept {
        return {0, 0};
    }
    virtual void draw_inline(Point2i /*pos*/, std::int32_t /*row_h*/,
                             const render::DrawListWrapper& /*dl*/,
                             const InputState& /*input*/, float /*delta_time*/) {}

    void add_inline(Element* child) {
        if (child) {
            inline_children_.push_back(child);
            children_.push_back(child);
        }
    }
    [[nodiscard]] const std::vector<Element*>& inline_children() const noexcept {
        return inline_children_;
    }

protected:
    std::int32_t draw_inline_children(Point2i row_pos, std::int32_t row_width,
                                      std::int32_t row_h, const render::DrawListWrapper& dl,
                                      const InputState& input, float delta_time);
    void draw_badges(Point2i text_end, std::int32_t row_h, const render::DrawListWrapper& dl,
                     const InputState& input, float delta_time);

    Rect2i bounds_{};                  // +204..+216
    std::int32_t label_offset_{14};    // +196
    float hover_alpha_{0.0f};          // +256 (dword 64)
    float active_alpha_{0.0f};         // +260 (dword 65)
    std::uint32_t focus_state_{0};     // +264 (dword 66)
    bool visible_{true};
    bool indented_{false};
    std::vector<std::string> desc_lines_;
    float desc_hover_alpha_{0.0f};
    std::vector<WarningEntry> warnings_;
    float warn_hover_alpha_{0.0f};
    std::vector<Element*> children_;   // +320 (dword 80..81)
    std::vector<Element*> inline_children_;
};

// Reconstructed from sub_4045C3C0 / sub_4045BDE0 (c_label): plain text row with inline children.
class Label : public Element {
public:
    Label() = default;
    explicit Label(std::string text) noexcept : text_(std::move(text)) {}

    [[nodiscard]] std::string_view label() const noexcept override { return text_; }
    std::int32_t draw(Point2i pos, std::int32_t width,
                      const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 21; }

private:
    std::string text_;
};

// Reconstructed from ui_checkbox_ctor (0x401393e0) and ui_checkbox_render (0x40435660).
class Checkbox : public Element {
public:
    Checkbox() = default;
    explicit Checkbox(std::string label, bool default_val = false) noexcept;

    [[nodiscard]] bool checked() const noexcept { return value_; }
    void set_checked(bool state) noexcept { value_ = state; }
    [[nodiscard]] std::string_view label() const noexcept override { return label_; }

    std::int32_t draw(Point2i pos, std::int32_t width,
                      const render::DrawListWrapper& dl,
                      const InputState& input, float delta_time) override;
    [[nodiscard]] std::int32_t calc_height() const noexcept override { return 21; }

private:
    std::string label_;
    bool value_{false};        // +340
    float check_alpha_{0.0f};  // +336
};

// Render-pass search context matching c_menu_window__render / c_groupbox__draw globals.
[[nodiscard]] bool in_search_render() noexcept;
[[nodiscard]] bool force_search_match() noexcept;
[[nodiscard]] std::string_view search_query_view() noexcept;
void set_search_render_state(bool active, std::string_view query) noexcept;
void set_force_search_match(bool force) noexcept;
[[nodiscard]] bool contains_icase(std::string_view haystack, std::string_view needle) noexcept;

} // namespace primordial::ui
