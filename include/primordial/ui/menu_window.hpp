#pragma once

#include "primordial/ui/groupbox.hpp"
#include "primordial/ui/input.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace primordial::render {
class DrawListWrapper;
enum class MenuIconId : std::size_t;
enum class WeaponIconId : std::size_t;
} // namespace primordial::render

namespace primordial::ui {

struct GroupboxSlot {
    Groupbox* groupbox{nullptr};
    std::int32_t column{0};
};

// Reconstructed from sub_40458020 (c_subtab).
class MenuSubtab {
public:
    explicit MenuSubtab(std::string name) noexcept : name_(std::move(name)) {}
    virtual ~MenuSubtab() = default;

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] bool is_visible() const noexcept; // sub_40459510 + sub_404594E0
    [[nodiscard]] bool base_visible() const noexcept { return visible_; }
    [[nodiscard]] virtual bool is_enabled() const noexcept { return true; }
    virtual void on_deactivate() noexcept;

    void set_visible(bool visible) noexcept { visible_ = visible; }
    void set_weapon_icon(render::WeaponIconId icon) noexcept { weapon_icon_ = icon; }
    [[nodiscard]] render::WeaponIconId weapon_icon() const noexcept { return weapon_icon_; }
    void add_groupbox(Groupbox* groupbox, std::int32_t column = 0);
    void clear_groupboxes() noexcept { groups_.clear(); }
    void set_auto_balance(bool enabled) noexcept { auto_balance_ = enabled; }
    [[nodiscard]] bool auto_balance() const noexcept { return auto_balance_; }
    void set_allow_reorder(bool allowed) noexcept { allow_reorder_ = allowed; }
    void set_rect(const Rect2i& rect) noexcept { rect_ = rect; } // sub_404594B0
    [[nodiscard]] const std::vector<GroupboxSlot>& groups() const noexcept { return groups_; }
    void capture_default_groups() { default_groups_ = groups_; }
    [[nodiscard]] const std::vector<GroupboxSlot>& default_groups() const noexcept {
        return default_groups_;
    }
    void set_groups(std::vector<GroupboxSlot> groups) { groups_ = std::move(groups); }

    void draw(const render::DrawListWrapper& dl, const InputState& input, float delta_time,
              float wheel_delta, bool fade_active);

private:
    void apply_groupbox_reorder(Groupbox* dragged, Point2i drag_pos);

    std::string name_;
    Rect2i rect_{};                      // +84..+96
    std::int32_t column_count_{1};       // +100
    bool has_scrollbar_{false};          // +108
    bool scrollbar_hovered_{false};      // +109
    bool scrollbar_dragging_{false};     // +110
    float scrollbar_hover_t_{0.0f};      // 0x40458730 thumb hover alpha
    std::int32_t drag_offset_y_{0};      // +112
    std::int32_t scroll_offset_{0};      // +116
    std::int32_t scroll_target_{0};      // +120
    std::int32_t max_scroll_{0};         // +124
    bool auto_balance_{false};           // +128
    bool allow_reorder_{true};
    bool was_reordering_{false};
    bool visible_{true};                 // +129 (sub_40459510)
    render::WeaponIconId weapon_icon_{static_cast<render::WeaponIconId>(0xFFFFFFFFu)}; // +104
    std::vector<GroupboxSlot> groups_;   // +836
    std::vector<GroupboxSlot> default_groups_;
};

// 20-byte slot observed in sub_4045AB20 (stride = 20 / 5 dwords).
struct SubtabSlot {
    MenuSubtab* subtab{nullptr};
    float hover_alpha{0.0f};  // +4
    float active_alpha{0.0f}; // +8
    std::uint32_t reserved_c{0};
    std::uint32_t reserved_10{0};
};

// Reconstructed from sub_4045AB20 (c_tab).
class MenuTab {
public:
    explicit MenuTab(std::string name, std::string icon_glyph = {},
                     render::MenuIconId icon_id = static_cast<render::MenuIconId>(8)) noexcept
        : name_(std::move(name)), icon_glyph_(std::move(icon_glyph)), icon_id_(icon_id) {}

    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const std::string& icon_glyph() const noexcept { return icon_glyph_; }
    [[nodiscard]] render::MenuIconId icon_id() const noexcept { return icon_id_; }
    void set_icon_id(render::MenuIconId icon_id) noexcept { icon_id_ = icon_id; }
    [[nodiscard]] bool is_visible() const noexcept { return visible_; }
    void set_visible(bool visible) noexcept { visible_ = visible; }
    void set_rect(const Rect2i& rect) noexcept { rect_ = rect; } // sub_4045BDB0
    [[nodiscard]] const Rect2i& rect() const noexcept { return rect_; }

    void add_subtab(MenuSubtab* subtab);
    void remove_subtab(MenuSubtab* subtab);
    void set_always_show_sidebar(bool show) noexcept { always_show_sidebar_ = show; }
    [[nodiscard]] const std::vector<SubtabSlot>& subtabs() const noexcept { return subtabs_; }
    void draw(const render::DrawListWrapper& dl, const InputState& input, float delta_time,
              float wheel_delta, bool fade_active);

private:
    std::string name_;
    std::string icon_glyph_;
    render::MenuIconId icon_id_{static_cast<render::MenuIconId>(8)};
    bool visible_{true};
    bool always_show_sidebar_{false};
    Rect2i rect_{};                   // +0x94 (148)
    std::int32_t scroll_offset_{0};   // +0xA4 (164)
    std::uint32_t active_subtab_{0};  // +0xA8 (168)
    std::vector<SubtabSlot> subtabs_; // +0xAC (172)
};

// 20-byte slot observed in sub_4045F210 (stride = 20).
struct TabSlot {
    MenuTab* tab{nullptr};
    float hover_alpha{0.0f};  // +4
    float active_alpha{0.0f}; // +8
    std::uint32_t reserved_c{0};
    std::uint32_t reserved_10{0};
};

class Element;

// Reconstructed from sub_404322F0, sub_4045F210, and sub_404611C0 (c_menu_window).
class MenuWindow {
public:
    static constexpr std::int32_t kDefaultWidth = 860;  // 0x404322F0: half_w - 430.0f
    static constexpr std::int32_t kDefaultHeight = 605; // 0x404322F0: half_h - 302.5f

    void initialize_centered(std::int32_t screen_w, std::int32_t screen_h) noexcept;
    [[nodiscard]] bool initialized() const noexcept { return initialized_; }

    void add_tab(MenuTab* tab);
    void set_header_search(Element* search) noexcept { header_search_ = search; }

    void update_and_draw(render::DrawListWrapper& dl, const InputState& input, float delta_time,
                         float wheel_delta);

    [[nodiscard]] bool is_open() const noexcept { return is_open_; }
    void set_open(bool open) noexcept { is_open_ = open; }
    void set_toggle_key(std::int32_t button_code) noexcept { toggle_key_ = button_code; }
    void set_locked(bool locked) noexcept { locked_ = locked; }
    [[nodiscard]] bool is_legit_mode() const noexcept { return legit_mode_; }
    void set_legit_mode(bool legit) noexcept { legit_mode_ = legit; }
    [[nodiscard]] Point2i pos() const noexcept { return pos_; }
    [[nodiscard]] Point2i size() const noexcept { return size_; }
    [[nodiscard]] const std::vector<TabSlot>& tabs() const noexcept { return tabs_; }
    void apply_layout_bounds(Point2i new_pos, Point2i new_size, std::int32_t screen_w,
                             std::int32_t screen_h) noexcept;
    void apply_loaded_size_centered(Point2i new_size, std::int32_t screen_w,
                                    std::int32_t screen_h) noexcept;

private:
    Point2i pos_{};                // +0x3C (60)
    Point2i size_{kDefaultWidth, kDefaultHeight}; // +0x44 (68)
    Point2i drag_pos_{};           // +0x4C (76)
    Rect2i content_rect_{};        // +0x5C (92)
    bool is_dragging_{false};      // +0x6C (108)
    Point2i drag_start_mouse_{};   // +0x70 (112)
    bool resizable_{true};         // +0x78 (120)
    bool is_resizing_{false};      // +0x79 (121)
    Point2i resize_offset_{};      // +0x7C (124)
    Point2i resize_delta_{};       // +0x84 (132)
    Point2i min_size_{kDefaultWidth, kDefaultHeight}; // +0x8C (140)
    float open_alpha_{0.0f};       // +0x94 (148)
    bool initialized_{false};      // +0x98 (152)
    bool is_open_{false};          // +0x99 (153)
    bool locked_{false};
    bool legit_mode_{false};       // 0x4079EC24 (Rage / Legit toggle)
    float mode_hover_alpha_{0.0f}; // 0x40CA8C84 + 0x2135C
    float mode_toggle_time_{-10.0f}; // 0x40CA8C84 + 0x21354
    std::int32_t toggle_key_{0};   // +0x9C (156)
    Element* header_search_{nullptr};
    MenuSubtab search_subtab_{"search results"};
    std::vector<TabSlot> tabs_;    // +0xD4 (212)
    std::uint32_t active_tab_{0};  // +0xE0 (224)
};

} // namespace primordial::ui
