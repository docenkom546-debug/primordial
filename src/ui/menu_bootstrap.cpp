#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/engine/client_hooks.hpp"
#include "primordial/engine/exploits.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/render/weapon_icons_rgba.hpp"
#include "primordial/ui/checkbox.hpp"
#include "primordial/ui/color_textbox_widgets.hpp"
#include "primordial/ui/extra_widgets.hpp"
#include "primordial/ui/primordial_config.hpp"
#include "primordial/ui/widgets.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace primordial::ui {

namespace {

MenuWindow g_window;
InputState g_input;

std::deque<MenuTab> g_tabs;
std::deque<MenuSubtab> g_subtabs;
std::deque<Groupbox> g_groupboxes;
std::deque<Label> g_labels;
std::deque<Checkbox> g_checkboxes;
std::deque<Slider> g_sliders;
std::deque<Combobox> g_comboboxes;
std::deque<MultiCombo> g_multicombos;
std::deque<Keybind> g_keybinds;
std::deque<ColorPicker> g_colorpickers;
std::deque<Textbox> g_textboxes;
std::deque<Button> g_buttons;
std::deque<ButtonRow> g_button_rows;
std::deque<Listbox> g_listboxes;

Textbox g_tb_header_search("", "Search...", {}, true);
std::vector<MenuSubtab*> g_rage_subtabs;
std::vector<MenuSubtab*> g_legit_subtabs;
MenuTab* g_tab_antiaim = nullptr;
MenuTab* g_tab_scripts = nullptr;

struct LoadedScriptEntry {
    std::string filename;
    std::string display_name;
    MenuSubtab* subtab{nullptr};
};
std::vector<LoadedScriptEntry> g_loaded_scripts;

struct ConfigBinding {
    enum class Kind { cb, sl, cmb, mc, kb, cp, row, list };
    enum class Section : std::uint8_t {
        aimbot = 0,
        antiaim = 1,
        visuals = 2,
        misc = 3,
        skins = 4,
        scripts = 5,
    };
    Kind kind;
    Section section{Section::aimbot};
    std::string key;
    void* ptr;
    bool def_bool{false};
    float def_float{0.0f};
    std::size_t def_idx{0};
    std::uint32_t def_mask{0};
    std::int32_t def_key{0};
    KeybindMode def_kb_mode{KeybindMode::off};
    render::Color4u8 def_col{255, 255, 255, 255};
};
std::vector<ConfigBinding> g_cfg_bindings;
std::unordered_map<std::string_view, std::size_t> g_cfg_index;

void capture_default_values() {
    for (auto& b : g_cfg_bindings) {
        switch (b.kind) {
        case ConfigBinding::Kind::cb:
            b.def_bool = static_cast<const Checkbox*>(b.ptr)->checked();
            break;
        case ConfigBinding::Kind::sl:
            b.def_float = static_cast<const Slider*>(b.ptr)->value();
            break;
        case ConfigBinding::Kind::cmb:
            b.def_idx = static_cast<const Combobox*>(b.ptr)->selected_index();
            break;
        case ConfigBinding::Kind::row:
            b.def_idx = static_cast<const ButtonRow*>(b.ptr)->selected_index();
            break;
        case ConfigBinding::Kind::list:
            b.def_idx = static_cast<const Listbox*>(b.ptr)->selected_index();
            break;
        case ConfigBinding::Kind::kb: {
            const auto* kb = static_cast<const Keybind*>(b.ptr);
            b.def_key = kb->key();
            b.def_kb_mode = kb->mode();
            break;
        }
        case ConfigBinding::Kind::cp:
            b.def_col = static_cast<const ColorPicker*>(b.ptr)->color();
            break;
        case ConfigBinding::Kind::mc: {
            std::uint32_t mask = 0;
            const auto& items = static_cast<const MultiCombo*>(b.ptr)->items();
            for (std::size_t i = 0; i < items.size() && i < 32; ++i) {
                if (items[i].second) mask |= (1u << i);
            }
            b.def_mask = mask;
            break;
        }
        }
    }
}

[[nodiscard]] const ConfigBinding* find_cfg(std::string_view key) noexcept {
    const auto it = g_cfg_index.find(key);
    if (it == g_cfg_index.end() || it->second >= g_cfg_bindings.size()) {
        return nullptr;
    }
    return &g_cfg_bindings[it->second];
}
Textbox* g_cfg_name_box = nullptr;
Listbox* g_cfg_list_box = nullptr;
Listbox* g_lua_list_box = nullptr;
MultiCombo* g_mc_cfg_manage = nullptr;
std::unordered_map<std::string, std::string> g_config_paths;
float g_fs_refresh_accum = 0.0f;

ColorPicker* g_cp_accent_color = nullptr;
Checkbox* g_cb_lock_layout = nullptr;
Checkbox* g_cb_hide_watermark = nullptr;
Keybind* g_kb_window_toggle = nullptr;

ButtonRow* g_row_info_logs = nullptr;
Checkbox* g_cb_log_damage = nullptr;
Checkbox* g_cb_log_hurt = nullptr;
Checkbox* g_cb_log_purchase = nullptr;
Checkbox* g_cb_log_aimbot = nullptr;
std::array<std::array<bool, 4>, 2> g_info_logs{};
std::size_t g_active_log_tab = 0;
std::array<std::array<std::atomic<bool>, 4>, 2> g_info_log_flags{};
std::atomic<std::uint32_t> g_info_log_accent_abgr{0xFFA49AC1u};

struct ScreenLogEntry {
    std::vector<InfoLogSegment> segments;
    std::uint64_t spawn_ms{0};
};
std::deque<ScreenLogEntry> g_screen_logs;
std::mutex g_info_log_mtx;

void sync_info_log_atomics() noexcept {
    for (std::size_t ch = 0; ch < 2; ++ch) {
        for (std::size_t tp = 0; tp < 4; ++tp) {
            g_info_log_flags[ch][tp].store(g_info_logs[ch][tp], std::memory_order_relaxed);
        }
    }
}

void save_active_info_log_widgets() noexcept {
    if (g_active_log_tab >= g_info_logs.size()) return;
    if (g_cb_log_damage) g_info_logs[g_active_log_tab][0] = g_cb_log_damage->checked();
    if (g_cb_log_hurt) g_info_logs[g_active_log_tab][1] = g_cb_log_hurt->checked();
    if (g_cb_log_purchase) g_info_logs[g_active_log_tab][2] = g_cb_log_purchase->checked();
    if (g_cb_log_aimbot) g_info_logs[g_active_log_tab][3] = g_cb_log_aimbot->checked();
    sync_info_log_atomics();
}

void load_active_info_log_widgets() noexcept {
    if (g_active_log_tab >= g_info_logs.size()) return;
    if (g_cb_log_damage) g_cb_log_damage->set_checked(g_info_logs[g_active_log_tab][0]);
    if (g_cb_log_hurt) g_cb_log_hurt->set_checked(g_info_logs[g_active_log_tab][1]);
    if (g_cb_log_purchase) g_cb_log_purchase->set_checked(g_info_logs[g_active_log_tab][2]);
    if (g_cb_log_aimbot) g_cb_log_aimbot->set_checked(g_info_logs[g_active_log_tab][3]);
    sync_info_log_atomics();
}

ButtonRow* g_row_ind_type = nullptr;
Checkbox* g_cb_ind_enable = nullptr;
Slider* g_sl_ind_alpha = nullptr;
Checkbox* g_cb_ind_no_header = nullptr;
Checkbox* g_cb_ind_spec_all = nullptr;
Checkbox* g_cb_ind_show_mode = nullptr;
Checkbox* g_cb_ind_kb_all = nullptr;
Checkbox* g_cb_ind_kb_mode = nullptr;
Checkbox* g_cb_ind_always_on = nullptr;
Checkbox* g_cb_ind_kb_key = nullptr;
MultiCombo* g_mc_ind_exploits = nullptr;
std::array<ColorPicker*, 4> g_skin_custom_colors{};

struct FilterBinding {
    Textbox* filter{nullptr};
    Listbox* list{nullptr};
    std::vector<std::string> all_items;
    std::string last_query;
};
std::vector<FilterBinding> g_filter_bindings;

struct HudDragBox {
    Point2i pos{};
    bool initialized{false};
    bool dragging{false};
    Point2i drag_offset{};
};

struct IndPanelState {
    bool enabled{false};
    float transparency{50.0f};
    bool disable_header{false};
    HudDragBox drag;
};
std::array<IndPanelState, 3> g_ind_panels{};
std::size_t g_active_ind_tab = 0;
std::vector<std::string> g_spectators;

ButtonRow* g_row_players_team = nullptr;
Element* g_players_vis_only = nullptr;

Combobox* g_aa_state_builder = nullptr;
struct AntiAimProfileControls {
    Checkbox* override_cb{nullptr};
    Combobox* side{nullptr};
    Combobox* default_side{nullptr};
    Slider* left_amt{nullptr};
    Slider* right_amt{nullptr};
    Slider* yaw_offset{nullptr};
    Checkbox* add_yaw{nullptr};
    Slider* add_yaw_left{nullptr};
    Slider* add_yaw_right{nullptr};
    Combobox* modifier{nullptr};
    Combobox* jitter_type{nullptr};
    Slider* degree{nullptr};
    Combobox* delay_mode{nullptr};
    Slider* delay{nullptr};
    Checkbox* delay_range{nullptr};
    Slider* delay_from{nullptr};
    Slider* delay_to{nullptr};
    Checkbox* body_yaw{nullptr};
    Checkbox* body_jitter{nullptr};
    Slider* left_limit{nullptr};
    Slider* right_limit{nullptr};
};
constexpr std::array<const char*, 10> kAntiAimStates{
    "Global", "Standing", "Running", "Walking", "Air", "Airc", "Crouch", "Crouching", "Fakelag", "Freestand"};
std::array<AntiAimProfileControls, kAntiAimStates.size()> g_aa_profiles{};

ButtonRow* g_row_models = nullptr;
Checkbox* g_cb_mdl_enable = nullptr;
Element* g_mdl_disable_occ = nullptr;
Combobox* g_mdl_type_local = nullptr;
Combobox* g_mdl_type_enemy = nullptr;
Combobox* g_mdl_type_friendly = nullptr;
Element* g_mdl_interp = nullptr;
Element* g_mdl_recent_hit = nullptr;
Element* g_mdl_expiry = nullptr;
Combobox* g_mdl_glow_style = nullptr;
ColorPicker* g_mdl_glow_col = nullptr;
Combobox* g_mdl_mat_style = nullptr;
Label* g_lbl_mdl_color = nullptr;
ColorPicker* g_cp_mdl_color = nullptr;
Checkbox* g_cb_mdl_xqz = nullptr;
ColorPicker* g_cp_mdl_xqz = nullptr;
Slider* g_sl_mdl_refl = nullptr;
ColorPicker* g_cp_mdl_refl = nullptr;
Slider* g_sl_mdl_pearl = nullptr;
Slider* g_sl_mdl_shine = nullptr;
ColorPicker* g_cp_mdl_shine = nullptr;
Slider* g_sl_mdl_rim = nullptr;
Checkbox* g_cb_mdl_glow_ov = nullptr;
ColorPicker* g_cp_mdl_glow_ov = nullptr;
std::vector<Element*> g_mdl_mat_always;

// Per-team (0=Local, 1=Enemy, 2=Friendly) and per-type (0..5) Models storage
// matching primordial.bin sub_401F6800 (slot = team * 6 + type) and sub_401FA7E0 (glow).
std::array<bool, 3> g_mdl_team_enabled{};
std::array<ModelChamsProfile, 18> g_mdl_chams_profiles{};
std::array<ModelGlowProfile, 3> g_mdl_glow_profiles{};
std::size_t g_mdl_last_team = 0;
std::size_t g_mdl_last_type = 0;
bool g_mdl_profiles_synced = false;

std::vector<Element*> g_ind_spec_elems;
std::vector<Element*> g_ind_kb_elems;
MultiCombo* g_ind_kb_rage = nullptr;
MultiCombo* g_ind_kb_legit = nullptr;
std::vector<Element*> g_ind_exp_elems;

struct VisRule {
    enum class Kind { cb_true, cmb_nonzero, cmb_eq, row_nonzero, mc_any, mc_bit, fn };
    Kind kind{Kind::cb_true};
    const void* ctrl{nullptr};
    std::size_t arg{0};
    bool (*fn_ptr)(){nullptr};
    Element* target{nullptr};
    const Checkbox* gate{nullptr};
};
std::vector<VisRule> g_vis_rules;

Checkbox* g_cb_gp_enable = nullptr;
Checkbox* g_cb_gp_radius = nullptr;
Checkbox* g_cb_world_arrows = nullptr;
Checkbox* g_cb_dir_arrows = nullptr;
Combobox* g_cmb_hitsound = nullptr;
Combobox* g_cmb_killsound = nullptr;
Checkbox* g_cb_bt_enemy = nullptr;
Checkbox* g_cb_bt_hits = nullptr;
Checkbox* g_cb_bt_misses = nullptr;
Checkbox* g_cb_bt_friendly = nullptr;
Checkbox* g_cb_gren_proj = nullptr;
Checkbox* g_cb_gren_danger = nullptr;
Combobox* g_cmb_fp_type = nullptr;
Combobox* g_cmb_arm_chams = nullptr;
Combobox* g_cmb_wpn_chams = nullptr;
Combobox* g_cmb_smoke = nullptr;
Checkbox* g_cb_buy_enable = nullptr;

[[nodiscard]] bool any_multi(const MultiCombo* mc) noexcept {
    if (!mc) return false;
    for (std::size_t i = 0; i < mc->items().size(); ++i) {
        if (mc->is_selected(i)) return true;
    }
    return false;
}

std::int32_t g_screen_w = 1920;
std::int32_t g_screen_h = 1080;

std::string get_config_dir() {
    char appdata[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    std::string base = (len > 0 && len < MAX_PATH) ? std::string(appdata) : std::string(".");
    std::string root = base + "\\primordial_reconstructed";
    CreateDirectoryA(root.c_str(), nullptr);
    std::string cfg_dir = root + "\\configs";
    CreateDirectoryA(cfg_dir.c_str(), nullptr);
    return cfg_dir;
}

std::string sanitize_name(std::string name) {
    for (char& ch : name) {
        if (ch == '\\' || ch == '/' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') {
            ch = '_';
        }
    }
    return name;
}

std::string config_path_for(std::string_view cfg_name) {
    const std::string key(cfg_name);
    if (const auto it = g_config_paths.find(key); it != g_config_paths.end()) {
        return it->second;
    }
    return get_config_dir() + "\\" + key + ".cfg";
}

bool ends_with_cfg_ci(std::string_view s) {
    if (s.size() <= 4) return false;
    const auto tail = s.substr(s.size() - 4);
    return tail[0] == '.' &&
           std::tolower(static_cast<unsigned char>(tail[1])) == 'c' &&
           std::tolower(static_cast<unsigned char>(tail[2])) == 'f' &&
           std::tolower(static_cast<unsigned char>(tail[3])) == 'g';
}

std::string active_config_name() {
    if (g_cfg_list_box && !g_cfg_list_box->items().empty()) {
        const auto idx = g_cfg_list_box->selected_index();
        if (idx < g_cfg_list_box->items().size()) {
            return sanitize_name(g_cfg_list_box->items()[idx]);
        }
    }
    if (g_cfg_name_box && !g_cfg_name_box->text().empty()) {
        return sanitize_name(g_cfg_name_box->text());
    }
    return {};
}

void refresh_config_list() {
    if (!g_cfg_list_box) return;
    const std::string dir = get_config_dir();
    const std::string pattern = dir + "\\*";
    std::vector<std::pair<std::string, std::string>> entries;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && fd.cFileName[0] != '\0') {
                std::string raw = fd.cFileName;
                entries.emplace_back(dir + "\\" + raw, std::move(raw));
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    std::vector<std::string> found;
    std::unordered_map<std::string, std::string> new_paths;
    found.reserve(entries.size());
    for (const auto& [full_path, raw_name] : entries) {
        std::string display = ends_with_cfg_ci(raw_name)
                                  ? raw_name.substr(0, raw_name.size() - 4)
                                  : raw_name;
        if (display.empty() || new_paths.contains(display)) {
            display = raw_name;
        }
        if (!display.empty() && !new_paths.contains(display)) {
            new_paths.emplace(display, full_path);
            found.push_back(std::move(display));
        }
    }

    std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) {
        const std::size_t n = std::min(a.size(), b.size());
        for (std::size_t i = 0; i < n; ++i) {
            const int ca = std::tolower(static_cast<unsigned char>(a[i]));
            const int cb = std::tolower(static_cast<unsigned char>(b[i]));
            if (ca != cb) return ca < cb;
        }
        return a.size() < b.size();
    });

    if (found == g_cfg_list_box->items() && new_paths == g_config_paths) {
        return;
    }

    const bool was_empty = g_cfg_list_box->items().empty();
    std::string prev_sel;
    if (!was_empty && g_cfg_list_box->selected_index() < g_cfg_list_box->items().size()) {
        prev_sel = g_cfg_list_box->items()[g_cfg_list_box->selected_index()];
    }

    g_config_paths = std::move(new_paths);
    g_cfg_list_box->set_items(std::move(found));

    if (!prev_sel.empty()) {
        const auto& items = g_cfg_list_box->items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i] == prev_sel) {
                g_cfg_list_box->set_selected_index(i);
                break;
            }
        }
    } else if (was_empty && !g_cfg_list_box->items().empty()) {
        g_cfg_list_box->set_selected_index(0);
    }
}

std::string get_scripts_dir() {
    char appdata[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    std::string base = (len > 0 && len < MAX_PATH) ? std::string(appdata) : std::string(".");
    std::string root = base + "\\primordial_reconstructed";
    CreateDirectoryA(root.c_str(), nullptr);
    std::string dir = root + "\\scripts";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir;
}

[[nodiscard]] bool icase_contains(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    const auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                                [](char a, char b) noexcept {
                                    return std::tolower(static_cast<unsigned char>(a)) ==
                                           std::tolower(static_cast<unsigned char>(b));
                                });
    return it != hay.end();
}

void apply_listbox_filter(FilterBinding& fb, bool force = false) {
    if (!fb.filter || !fb.list) return;
    const std::string& q = fb.filter->text();
    if (!force && q == fb.last_query) return;
    fb.last_query = q;
    if (q.empty()) {
        fb.list->set_items(fb.all_items);
        return;
    }
    std::vector<std::string> filtered;
    for (const auto& item : fb.all_items) {
        if (icase_contains(item, q)) {
            filtered.push_back(item);
        }
    }
    if (filtered.empty()) {
        filtered.emplace_back("none");
    }
    fb.list->set_items(std::move(filtered));
}

void register_filter_pair(Textbox* tb, Listbox* lb) {
    if (!tb || !lb) return;
    g_filter_bindings.push_back(FilterBinding{tb, lb, lb->items(), {}});
}

void refresh_scripts_list() {
    if (!g_lua_list_box) return;
    std::vector<std::string> found;
    const std::string pattern = get_scripts_dir() + "\\*.lua";
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && fd.cFileName[0] != '\0') {
                found.emplace_back(fd.cFileName);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (found.empty()) found = {"none"};
    for (auto& fb : g_filter_bindings) {
        if (fb.list == g_lua_list_box) {
            if (found == fb.all_items) return;
            fb.all_items = std::move(found);
            apply_listbox_filter(fb, true);
            return;
        }
    }
    if (found != g_lua_list_box->items()) {
        g_lua_list_box->set_items(std::move(found));
    }
}

void reset_all_to_defaults() {
    g_window.set_legit_mode(false);
    g_ind_panels = {};
    g_active_ind_tab = 0;
    if (g_row_ind_type) g_row_ind_type->set_selected_index(0);
    g_info_logs = {};
    g_active_log_tab = 0;
    if (g_row_info_logs) g_row_info_logs->set_selected_index(0);
    sync_info_log_atomics();
    g_mdl_team_enabled = {};
    g_mdl_chams_profiles = {};
    g_mdl_glow_profiles = {};
    g_mdl_last_team = 0;
    g_mdl_last_type = 0;
    g_mdl_profiles_synced = false;
    for (const auto& b : g_cfg_bindings) {
        switch (b.kind) {
        case ConfigBinding::Kind::cb:
            static_cast<Checkbox*>(b.ptr)->set_checked(b.def_bool);
            break;
        case ConfigBinding::Kind::sl:
            static_cast<Slider*>(b.ptr)->set_value(b.def_float);
            break;
        case ConfigBinding::Kind::cmb:
            static_cast<Combobox*>(b.ptr)->set_selected_index(b.def_idx);
            break;
        case ConfigBinding::Kind::row:
            static_cast<ButtonRow*>(b.ptr)->set_selected_index(b.def_idx);
            break;
        case ConfigBinding::Kind::list:
            static_cast<Listbox*>(b.ptr)->set_selected_index(b.def_idx);
            break;
        case ConfigBinding::Kind::kb: {
            auto* kb = static_cast<Keybind*>(b.ptr);
            kb->set_key(b.def_key);
            kb->set_mode(b.def_kb_mode);
            break;
        }
        case ConfigBinding::Kind::cp:
            static_cast<ColorPicker*>(b.ptr)->reset_to_default();
            break;
        case ConfigBinding::Kind::mc: {
            auto* mc = static_cast<MultiCombo*>(b.ptr);
            for (std::size_t i = 0; i < mc->items().size() && i < 32; ++i) {
                mc->set_selected(i, (b.def_mask & (1u << i)) != 0);
            }
            break;
        }
        }
    }
}

std::string get_layout_path() {
    char appdata[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    std::string base = (len > 0 && len < MAX_PATH) ? std::string(appdata) : std::string(".");
    std::string root = base + "\\primordial_reconstructed";
    CreateDirectoryA(root.c_str(), nullptr);
    return root + "\\layout.cfg";
}

bool parse_kv_file(const std::string& path, std::unordered_map<std::string, std::string>& kv) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > (2 * 1024 * 1024)) return false;
    in.seekg(0, std::ios::beg);
    std::string raw(static_cast<std::size_t>(size), '\0');
    if (!in.read(raw.data(), size)) return false;
    if (raw.find('\0') != std::string::npos) return false;

    std::size_t line_pos = 0;
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF) {
        line_pos = 3;
    }
    while (line_pos < raw.size()) {
        std::size_t nl = raw.find('\n', line_pos);
        if (nl == std::string::npos) nl = raw.size();
        std::size_t len = nl - line_pos;
        if (len > 0 && raw[line_pos + len - 1] == '\r') --len;
        const std::string_view line(raw.data() + line_pos, len);
        const auto eq = line.find('=');
        if (eq != std::string_view::npos && eq > 0) {
            kv.emplace(std::string(line.substr(0, eq)), std::string(line.substr(eq + 1)));
        }
        line_pos = (nl < raw.size()) ? (nl + 1) : raw.size();
    }
    return !kv.empty();
}

void capture_default_layout() {
    for (const auto& tslot : g_window.tabs()) {
        if (!tslot.tab || tslot.tab->name() == "Scripts") continue;
        for (const auto& sslot : tslot.tab->subtabs()) {
            if (sslot.subtab) {
                sslot.subtab->capture_default_groups();
            }
        }
    }
}

void write_layout_entries(std::ostream& out) {
    const Point2i wpos = g_window.pos();
    const Point2i wsz = g_window.size();
    out << "win_pos_x=" << wpos.x << "\n";
    out << "win_pos_y=" << wpos.y << "\n";
    out << "win_size_x=" << wsz.x << "\n";
    out << "win_size_y=" << wsz.y << "\n";
    for (std::size_t idx = 0; idx < g_ind_panels.size(); ++idx) {
        if (g_ind_panels[idx].drag.initialized) {
            out << "ind_" << idx << "_px=" << g_ind_panels[idx].drag.pos.x << "\n";
            out << "ind_" << idx << "_py=" << g_ind_panels[idx].drag.pos.y << "\n";
        }
    }
    for (const auto& tslot : g_window.tabs()) {
        if (!tslot.tab || tslot.tab->name() == "Scripts") continue;
        for (const auto& sslot : tslot.tab->subtabs()) {
            if (!sslot.subtab || sslot.subtab->auto_balance()) continue;
            const auto& defs = sslot.subtab->default_groups();
            const auto& cur = sslot.subtab->groups();
            if (defs.empty() || cur.empty()) continue;
            out << "layout_sub_" << tslot.tab->name() << "|" << sslot.subtab->name() << "=";
            bool first = true;
            for (const auto& gslot : cur) {
                std::size_t def_idx = defs.size();
                for (std::size_t di = 0; di < defs.size(); ++di) {
                    if (defs[di].groupbox == gslot.groupbox) {
                        def_idx = di;
                        break;
                    }
                }
                if (def_idx >= defs.size()) continue;
                if (!first) out << ",";
                first = false;
                out << gslot.column << ":" << def_idx;
            }
            out << "\n";
        }
    }
}

void apply_layout_entries(const std::unordered_map<std::string, std::string>& kv) {
    const auto it_sx = kv.find("win_size_x");
    const auto it_sy = kv.find("win_size_y");
    const auto it_px = kv.find("win_pos_x");
    const auto it_py = kv.find("win_pos_y");
    if (it_sx != kv.end() && it_sy != kv.end()) {
        const Point2i new_sz{std::atoi(it_sx->second.c_str()), std::atoi(it_sy->second.c_str())};
        if (it_px != kv.end() && it_py != kv.end()) {
            const Point2i new_pos{std::atoi(it_px->second.c_str()), std::atoi(it_py->second.c_str())};
            g_window.apply_layout_bounds(new_pos, new_sz, g_screen_w, g_screen_h);
        } else {
            g_window.apply_loaded_size_centered(new_sz, g_screen_w, g_screen_h);
        }
    }

    for (std::size_t idx = 0; idx < g_ind_panels.size(); ++idx) {
        const std::string pfx = "ind_" + std::to_string(idx) + "_";
        const auto it_x = kv.find(pfx + "px");
        const auto it_y = kv.find(pfx + "py");
        if (it_x != kv.end() && it_y != kv.end()) {
            g_ind_panels[idx].drag.pos.x = std::clamp(
                std::atoi(it_x->second.c_str()), 0, (std::max)(0, g_screen_w - 120));
            g_ind_panels[idx].drag.pos.y = std::clamp(
                std::atoi(it_y->second.c_str()), 0, (std::max)(0, g_screen_h - 40));
            g_ind_panels[idx].drag.initialized = true;
        }
    }

    for (const auto& tslot : g_window.tabs()) {
        if (!tslot.tab || tslot.tab->name() == "Scripts") continue;
        for (const auto& sslot : tslot.tab->subtabs()) {
            if (!sslot.subtab || sslot.subtab->auto_balance()) continue;
            const auto& defs = sslot.subtab->default_groups();
            if (defs.empty()) continue;
            const std::string key =
                "layout_sub_" + tslot.tab->name() + "|" + sslot.subtab->name();
            const auto it = kv.find(key);
            if (it == kv.end() || it->second.empty()) continue;

            std::vector<bool> used(defs.size(), false);
            std::vector<GroupboxSlot> reordered;
            reordered.reserve(defs.size());
            std::size_t pos = 0;
            while (pos < it->second.size()) {
                const auto comma = it->second.find(',', pos);
                const std::string token =
                    (comma == std::string::npos) ? it->second.substr(pos)
                                                 : it->second.substr(pos, comma - pos);
                const auto colon = token.find(':');
                if (colon != std::string::npos && colon > 0 && colon + 1 < token.size()) {
                    const std::int32_t col = std::clamp(std::atoi(token.substr(0, colon).c_str()), 0, 3);
                    const std::size_t di =
                        static_cast<std::size_t>(std::strtoul(token.substr(colon + 1).c_str(), nullptr, 10));
                    if (di < defs.size() && !used[di] && defs[di].groupbox) {
                        used[di] = true;
                        reordered.push_back(GroupboxSlot{defs[di].groupbox, col});
                    }
                }
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            for (std::size_t di = 0; di < defs.size(); ++di) {
                if (!used[di] && defs[di].groupbox) {
                    reordered.push_back(defs[di]);
                }
            }
            if (!reordered.empty()) {
                sslot.subtab->set_groups(std::move(reordered));
            }
        }
    }
}

void save_layout_file() {
    std::ofstream out(get_layout_path(), std::ios::trunc);
    if (!out.is_open()) return;
    write_layout_entries(out);
}

void load_layout_file() {
    std::unordered_map<std::string, std::string> kv;
    if (parse_kv_file(get_layout_path(), kv)) {
        apply_layout_entries(kv);
    }
}

bool manage_allows(std::size_t idx) {
    if (!g_mc_cfg_manage) return true;
    const auto& items = g_mc_cfg_manage->items();
    if (idx >= items.size()) return true;
    return items[idx].second;
}

bool manage_allows_binding(const ConfigBinding& b) {
    if (b.key == "k554" || b.key == "k560") return false;
    if (b.kind == ConfigBinding::Kind::kb) return manage_allows(5);
    if (b.kind == ConfigBinding::Kind::cp) return manage_allows(6);
    static constexpr std::size_t kSectionToManageIdx[] = {0, 1, 2, 3, 4, 7};
    const std::size_t sec = static_cast<std::size_t>(b.section);
    if (sec >= std::size(kSectionToManageIdx)) return true;
    return manage_allows(kSectionToManageIdx[sec]);
}

bool read_config_file_raw(const std::string& path, std::string& raw) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > (8 * 1024 * 1024)) return false;
    in.seekg(0, std::ios::beg);
    raw.resize(static_cast<std::size_t>(size));
    return static_cast<bool>(in.read(raw.data(), size));
}

[[nodiscard]] std::size_t current_model_team() noexcept {
    return g_row_models ? std::min<std::size_t>(g_row_models->selected_index(), 2) : 0;
}

[[nodiscard]] std::size_t current_model_type(std::size_t team_i) noexcept {
    const Combobox* active_type =
        (team_i == 0) ? g_mdl_type_local : ((team_i == 1) ? g_mdl_type_enemy : g_mdl_type_friendly);
    return active_type ? std::min<std::size_t>(active_type->selected_index(), 5) : 0;
}

void save_model_slot(std::size_t team_i, std::size_t type_i) noexcept {
    if (team_i >= 3 || type_i >= 6) return;
    const std::size_t slot = team_i * 6 + type_i;
    g_mdl_team_enabled[team_i] = g_cb_mdl_enable && g_cb_mdl_enable->checked();
    auto& p = g_mdl_chams_profiles[slot];
    p.enabled = g_mdl_team_enabled[team_i];
    p.style = g_mdl_mat_style ? g_mdl_mat_style->selected_index() : 0;
    if (g_cp_mdl_color) p.color = g_cp_mdl_color->color();
    p.xqz = g_cb_mdl_xqz && g_cb_mdl_xqz->checked();
    if (g_cp_mdl_xqz) p.xqz_color = g_cp_mdl_xqz->color();
    if (g_sl_mdl_refl) p.reflectivity = g_sl_mdl_refl->value();
    if (g_cp_mdl_refl) p.refl_color = g_cp_mdl_refl->color();
    if (g_sl_mdl_pearl) p.pearlescence = g_sl_mdl_pearl->value();
    if (g_sl_mdl_shine) p.shine = g_sl_mdl_shine->value();
    if (g_cp_mdl_shine) p.shine_color = g_cp_mdl_shine->color();
    if (g_sl_mdl_rim) p.rim = g_sl_mdl_rim->value();
    p.glow_overlay = g_cb_mdl_glow_ov && g_cb_mdl_glow_ov->checked();
    if (g_cp_mdl_glow_ov) p.glow_ov_color = g_cp_mdl_glow_ov->color();

    auto& g = g_mdl_glow_profiles[team_i];
    g.enabled = g_mdl_team_enabled[team_i];
    g.style = g_mdl_glow_style ? g_mdl_glow_style->selected_index() : 0;
    if (g_mdl_glow_col) g.color = g_mdl_glow_col->color();
}

void load_model_slot(std::size_t team_i, std::size_t type_i) noexcept {
    if (team_i >= 3 || type_i >= 6) return;
    const std::size_t slot = team_i * 6 + type_i;
    if (g_cb_mdl_enable) g_cb_mdl_enable->set_checked(g_mdl_team_enabled[team_i]);
    const auto& p = g_mdl_chams_profiles[slot];
    if (g_mdl_mat_style) g_mdl_mat_style->set_selected_index(p.style);
    if (g_cp_mdl_color) g_cp_mdl_color->set_color(p.color);
    if (g_cb_mdl_xqz) g_cb_mdl_xqz->set_checked(p.xqz);
    if (g_cp_mdl_xqz) g_cp_mdl_xqz->set_color(p.xqz_color);
    if (g_sl_mdl_refl) g_sl_mdl_refl->set_value(p.reflectivity);
    if (g_cp_mdl_refl) g_cp_mdl_refl->set_color(p.refl_color);
    if (g_sl_mdl_pearl) g_sl_mdl_pearl->set_value(p.pearlescence);
    if (g_sl_mdl_shine) g_sl_mdl_shine->set_value(p.shine);
    if (g_cp_mdl_shine) g_cp_mdl_shine->set_color(p.shine_color);
    if (g_sl_mdl_rim) g_sl_mdl_rim->set_value(p.rim);
    if (g_cb_mdl_glow_ov) g_cb_mdl_glow_ov->set_checked(p.glow_overlay);
    if (g_cp_mdl_glow_ov) g_cp_mdl_glow_ov->set_color(p.glow_ov_color);

    const auto& g = g_mdl_glow_profiles[team_i];
    if (g_mdl_glow_style) g_mdl_glow_style->set_selected_index(g.style);
    if (g_mdl_glow_col) g_mdl_glow_col->set_color(g.color);
}

void reload_active_model_widgets() noexcept {
    const std::size_t team_i = current_model_team();
    const std::size_t type_i = current_model_type(team_i);
    load_model_slot(team_i, type_i);
    g_mdl_last_team = team_i;
    g_mdl_last_type = type_i;
    g_mdl_profiles_synced = true;
}

PrimordialConfigContext make_primordial_config_context() {
    PrimordialConfigContext ctx{};
    ctx.window = &g_window;
    ctx.legit_subtabs = g_legit_subtabs;
    for (std::size_t i = 0; i < g_ind_panels.size(); ++i) {
        ctx.indicators[i].enabled = &g_ind_panels[i].enabled;
        ctx.indicators[i].transparency = &g_ind_panels[i].transparency;
        ctx.indicators[i].disable_header = &g_ind_panels[i].disable_header;
        ctx.indicators[i].pos_x = &g_ind_panels[i].drag.pos.x;
        ctx.indicators[i].pos_y = &g_ind_panels[i].drag.pos.y;
        ctx.indicators[i].pos_initialized = &g_ind_panels[i].drag.initialized;
    }
    ctx.info_logs = &g_info_logs;
    ctx.mdl_team_enabled = &g_mdl_team_enabled;
    ctx.mdl_chams_profiles = &g_mdl_chams_profiles;
    ctx.mdl_glow_profiles = &g_mdl_glow_profiles;
    ctx.mdl_type_local = g_mdl_type_local;
    ctx.mdl_type_enemy = g_mdl_type_enemy;
    ctx.mdl_type_friendly = g_mdl_type_friendly;
    ctx.screen_w = g_screen_w;
    ctx.screen_h = g_screen_h;
    ctx.manage_allows = [](std::size_t idx) { return manage_allows(idx); };
    return ctx;
}

void save_config_by_name(std::string_view cfg_name) {
    if (cfg_name.empty()) return;
    save_active_info_log_widgets();
    if (g_mdl_profiles_synced && g_row_models) {
        save_model_slot(g_mdl_last_team, g_mdl_last_type);
    }
    const std::string path = config_path_for(cfg_name);
    JsonValue root = JsonValue::make_object();
    std::string existing_raw;
    if (read_config_file_raw(path, existing_raw)) {
        JsonValue existing_root;
        if (decode_primordial_config(existing_raw, existing_root)) {
            root = std::move(existing_root);
        }
    }
    const auto ctx = make_primordial_config_context();
    serialize_primordial_config(root, ctx);
    const std::string encoded = encode_primordial_config(root);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    out.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
}

void load_active_config() {
    const std::string cfg_name = active_config_name();
    if (cfg_name.empty()) return;
    const std::string path = config_path_for(cfg_name);

    std::string raw;
    if (read_config_file_raw(path, raw)) {
        JsonValue root;
        if (decode_primordial_config(raw, root)) {
            const auto ctx = make_primordial_config_context();
            apply_primordial_config(root, ctx);
            reload_active_model_widgets();
            load_active_info_log_widgets();
            if (manage_allows(3)) {
                save_layout_file();
                if (g_active_ind_tab < g_ind_panels.size()) {
                    if (g_cb_ind_enable) g_cb_ind_enable->set_checked(g_ind_panels[g_active_ind_tab].enabled);
                    if (g_sl_ind_alpha) g_sl_ind_alpha->set_value(g_ind_panels[g_active_ind_tab].transparency);
                    if (g_cb_ind_no_header) g_cb_ind_no_header->set_checked(g_ind_panels[g_active_ind_tab].disable_header);
                }
            }
            return;
        }
    }

    std::unordered_map<std::string, std::string> kv;
    if (!parse_kv_file(path, kv)) return;
    if (manage_allows(0)) {
        if (const auto lm = kv.find("legit_mode"); lm != kv.end()) {
            g_window.set_legit_mode(std::atoi(lm->second.c_str()) != 0);
        }
    }
    if (manage_allows(3)) {
        apply_layout_entries(kv);
        save_layout_file();
        for (std::size_t idx = 0; idx < g_ind_panels.size(); ++idx) {
            const std::string pfx = "ind_" + std::to_string(idx) + "_";
            if (const auto it = kv.find(pfx + "en"); it != kv.end()) {
                g_ind_panels[idx].enabled = std::atoi(it->second.c_str()) != 0;
            }
            if (const auto it = kv.find(pfx + "tr"); it != kv.end()) {
                g_ind_panels[idx].transparency = std::clamp(std::strtof(it->second.c_str(), nullptr), 0.0f, 100.0f);
            }
            if (const auto it = kv.find(pfx + "nh"); it != kv.end()) {
                g_ind_panels[idx].disable_header = std::atoi(it->second.c_str()) != 0;
            }
        }
        if (g_active_ind_tab < g_ind_panels.size()) {
            if (g_cb_ind_enable) g_cb_ind_enable->set_checked(g_ind_panels[g_active_ind_tab].enabled);
            if (g_sl_ind_alpha) g_sl_ind_alpha->set_value(g_ind_panels[g_active_ind_tab].transparency);
            if (g_cb_ind_no_header) g_cb_ind_no_header->set_checked(g_ind_panels[g_active_ind_tab].disable_header);
        }
        load_active_info_log_widgets();
    }
    for (const auto& b : g_cfg_bindings) {
        if (!manage_allows_binding(b)) continue;
        const auto it = kv.find(b.key);
        if (it == kv.end()) continue;
        switch (b.kind) {
        case ConfigBinding::Kind::cb:
            static_cast<Checkbox*>(b.ptr)->set_checked(std::atoi(it->second.c_str()) != 0); break;
        case ConfigBinding::Kind::sl:
            static_cast<Slider*>(b.ptr)->set_value(std::strtof(it->second.c_str(), nullptr)); break;
        case ConfigBinding::Kind::cmb:
            static_cast<Combobox*>(b.ptr)->set_selected_index(static_cast<std::size_t>(std::strtoul(it->second.c_str(), nullptr, 10))); break;
        case ConfigBinding::Kind::row:
            static_cast<ButtonRow*>(b.ptr)->set_selected_index(static_cast<std::size_t>(std::strtoul(it->second.c_str(), nullptr, 10))); break;
        case ConfigBinding::Kind::list:
            static_cast<Listbox*>(b.ptr)->set_selected_index(static_cast<std::size_t>(std::strtoul(it->second.c_str(), nullptr, 10))); break;
        case ConfigBinding::Kind::kb: {
            const auto comma = it->second.find(',');
            if (comma != std::string::npos) {
                auto* kb = static_cast<Keybind*>(b.ptr);
                kb->set_key(std::atoi(it->second.substr(0, comma).c_str()));
                kb->set_mode(static_cast<KeybindMode>(std::atoi(it->second.substr(comma + 1).c_str())));
            }
            break;
        }
        case ConfigBinding::Kind::cp: {
            std::vector<std::string> parts;
            std::size_t pos = 0;
            while (pos < it->second.size()) {
                const auto comma = it->second.find(',', pos);
                parts.push_back((comma == std::string::npos) ? it->second.substr(pos)
                                                             : it->second.substr(pos, comma - pos));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            auto* cp = static_cast<ColorPicker*>(b.ptr);
            cp->reset_to_default();
            if (parts.size() >= 4) {
                auto u8 = [&](std::size_t i) -> std::uint8_t {
                    return static_cast<std::uint8_t>(std::strtoul(parts[i].c_str(), nullptr, 10) & 0xFFu);
                };
                cp->set_color({u8(0), u8(1), u8(2), u8(3)});
                if (parts.size() >= 9) {
                    cp->set_color2({u8(5), u8(6), u8(7), u8(8)});
                    if (parts.size() >= 13) {
                        const float ra = (parts.size() >= 14) ? std::strtof(parts[12].c_str(), nullptr)
                                                              : (static_cast<float>(u8(3)) / 255.0f);
                        const float ps = (parts.size() >= 14) ? std::strtof(parts[13].c_str(), nullptr)
                                                              : std::strtof(parts[12].c_str(), nullptr);
                        cp->set_rainbow_params(std::strtof(parts[9].c_str(), nullptr),
                                               std::strtof(parts[10].c_str(), nullptr),
                                               std::strtof(parts[11].c_str(), nullptr), ra);
                        cp->set_pulse_speed(ps);
                    }
                    const int m = std::clamp(std::atoi(parts[4].c_str()), 0, 2);
                    cp->set_mode(static_cast<ColorPicker::Mode>(m));
                }
            }
            break;
        }
        case ConfigBinding::Kind::mc: {
            const std::uint32_t mask = static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10));
            auto* mc = static_cast<MultiCombo*>(b.ptr);
            for (std::size_t i = 0; i < mc->items().size() && i < 32; ++i) {
                mc->set_selected(i, (mask & (1u << i)) != 0);
            }
            break;
        }
        }
    }
}

void build_full_menu() {
    g_vis_rules.clear();
    g_mdl_mat_always.clear();
    g_filter_bindings.clear();

    auto vis_cb = [](const Checkbox* parent, Element* target, const Checkbox* gate = nullptr) {
        g_vis_rules.push_back({VisRule::Kind::cb_true, parent, 0, nullptr, target, gate});
    };
    auto vis_cmb_nz = [](const Combobox* parent, Element* target, const Checkbox* gate = nullptr) {
        g_vis_rules.push_back({VisRule::Kind::cmb_nonzero, parent, 0, nullptr, target, gate});
    };
    auto vis_cmb_eq = [](const Combobox* parent, std::size_t idx, Element* target,
                         const Checkbox* gate = nullptr) {
        g_vis_rules.push_back({VisRule::Kind::cmb_eq, parent, idx, nullptr, target, gate});
    };
    auto vis_mc_any = [](const MultiCombo* parent, Element* target,
                         const Checkbox* gate = nullptr) {
        g_vis_rules.push_back({VisRule::Kind::mc_any, parent, 0, nullptr, target, gate});
    };
    auto vis_mc_bit = [](const MultiCombo* parent, std::size_t idx, Element* target,
                         const Checkbox* gate = nullptr) {
        g_vis_rules.push_back({VisRule::Kind::mc_bit, parent, idx, nullptr, target, gate});
    };
    auto vis_fn = [](bool (*fn)(), Element* target) {
        g_vis_rules.push_back({VisRule::Kind::fn, nullptr, 0, fn, target, nullptr});
    };

    auto add_lbl = [](Groupbox* g, const char* label) -> Label* {
        auto& el = g_labels.emplace_back(label);
        g->add_element(&el);
        return &el;
    };
    auto cur_section = ConfigBinding::Section::aimbot;
    auto add_cb = [&](Groupbox* g, const char* key, const char* label,
                      bool def_val = false) -> Checkbox* {
        auto& el = g_checkboxes.emplace_back(label, def_val);
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::cb, cur_section, key, &el});
        return &el;
    };
    auto add_sl = [&](Groupbox* g, const char* key, const char* label, float lo, float hi,
                      float def, const char* sfx) -> Slider* {
        auto& el = g_sliders.emplace_back(label, lo, hi, def, sfx);
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::sl, cur_section, key, &el});
        return &el;
    };
    auto add_cmb = [&](Groupbox* g, const char* key, const char* label,
                       std::vector<std::string> opts) -> Combobox* {
        auto& el = g_comboboxes.emplace_back(label, std::move(opts), 0);
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::cmb, cur_section, key, &el});
        return &el;
    };
    auto add_mc = [&](Groupbox* g, const char* key, const char* label,
                      std::initializer_list<const char*> opts,
                      bool default_all = false) -> MultiCombo* {
        std::vector<MultiCombo::Item> items;
        for (const char* o : opts) items.emplace_back(o, default_all);
        auto& el = g_multicombos.emplace_back(label, std::move(items));
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::mc, cur_section, key, &el});
        return &el;
    };
    auto inline_kb = [&](Element* parent, const char* key, const char* label,
                         std::int32_t def_key = 0, KeybindMode def_mode = KeybindMode::off,
                         bool key_only = false, bool limit_modes = false) -> Keybind* {
        auto& el = g_keybinds.emplace_back(label, def_key, def_mode, key_only, limit_modes);
        parent->add_inline(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::kb, cur_section, key, &el});
        return &el;
    };
    auto inline_cp = [&](Element* parent, const char* key, const char* label,
                         render::Color4u8 def_col = render::Color4u8{255, 255, 255, 255},
                         bool show_alpha = true) -> ColorPicker* {
        auto& el = g_colorpickers.emplace_back(label, def_col, show_alpha);
        parent->add_inline(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::cp, cur_section, key, &el});
        return &el;
    };
    auto add_sub_grp = [](Groupbox* parent, const char* title) -> Groupbox* {
        auto& el = g_groupboxes.emplace_back(title, true);
        parent->add_element(&el);
        return &el;
    };
    auto add_tb = [](Groupbox* g, const char* label, const char* ph) -> Textbox* {
        auto& el = g_textboxes.emplace_back(label, ph);
        g->add_element(&el);
        return &el;
    };
    auto add_btn = [](Groupbox* g, const char* label) -> Button* {
        auto& el = g_buttons.emplace_back(label);
        g->add_element(&el);
        return &el;
    };
    auto add_row = [&](Groupbox* g, const char* key, const char* label,
                       std::vector<std::string> opts) -> ButtonRow* {
        auto& el = g_button_rows.emplace_back(label, std::move(opts), 0);
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::row, cur_section, key, &el});
        return &el;
    };
    auto add_list = [&](Groupbox* g, const char* key, const char* label,
                        std::vector<std::string> opts, std::int32_t visible_rows = 5) -> Listbox* {
        auto& el = g_listboxes.emplace_back(label, std::move(opts), 0, visible_rows);
        g->add_element(&el);
        g_cfg_bindings.push_back({ConfigBinding::Kind::list, cur_section, key, &el});
        return &el;
    };

    auto& tab_0 = g_tabs.emplace_back("Aimbot", "A", render::MenuIconId::aimbot_tab);
    g_window.add_tab(&tab_0);
    auto& sub_0_0 = g_subtabs.emplace_back("General");
    sub_0_0.set_auto_balance(false);
    tab_0.add_subtab(&sub_0_0);

    // Col 0: Aimbot, Misc (0x403C8BC0, 0x403C9C4A)
    auto& grp_0_0_0 = g_groupboxes.emplace_back("Aimbot");
    sub_0_0.add_groupbox(&grp_0_0_0, 0);
    inline_kb(add_lbl(&grp_0_0_0, "Enable"), "k2", "Enable Key");
    add_cb(&grp_0_0_0, "k3", "Autofire");
    add_cb(&grp_0_0_0, "k4", "Silent Aim");
    add_cb(&grp_0_0_0, "k5", "Shoot Through Walls", true);
    add_cb(&grp_0_0_0, "k6", "Resolve Antiaim", true);
    inline_kb(add_lbl(&grp_0_0_0, "Body Lean Resolver"), "k8", "Body Lean Resolver Key", 0, KeybindMode::off, false, true);
    auto* lbl_ovr_res = add_lbl(&grp_0_0_0, "Override Resolver");
    lbl_ovr_res->set_desc_text("Manually overrides the antiaim resolver for targeted players.");
    inline_kb(lbl_ovr_res, "k10", "Override Resolver Keys", 0, KeybindMode::off, false, true);

    auto& grp_0_0_1 = g_groupboxes.emplace_back("Misc");
    sub_0_0.add_groupbox(&grp_0_0_1, 0);
    inline_kb(add_lbl(&grp_0_0_1, "Autopeek"), "k12", "Autopeek", 0, KeybindMode::off);
    auto* cmb_ap_mode = add_cmb(&grp_0_0_1, "k13", "Autopeek Mode", {"Retreat Always", "Retreat On Shot"});
    inline_cp(cmb_ap_mode, "k14", "Autopeek Color");
    add_sl(&grp_0_0_1, "k15", "Zeusbot Hitchance", 0.0f, 100.0f, 50.0f, "%");
    add_cb(&grp_0_0_1, "k16", "Knifebot");

    // Col 1: Exploits (nested Doubletap & Hideshots), Fake Ping (0x403CE42F, 0x403D0323)
    auto& grp_0_0_4 = g_groupboxes.emplace_back("Exploits");
    sub_0_0.add_groupbox(&grp_0_0_4, 1);
    add_cb(&grp_0_0_4, "k26", "Force Prediction")
        ->set_desc_text("Forces client prediction to run during exploits.");
    auto* sub_dt = add_sub_grp(&grp_0_0_4, "Doubletap");
    inline_kb(add_lbl(sub_dt, "Enable"), "k28", "Doubletap Key");
    inline_kb(add_lbl(sub_dt, "Dont Use Charge"), "k30", "Dont Use charge key");
    add_cb(sub_dt, "k31", "Shift On Knife", true);
    add_cb(sub_dt, "k32", "Anti-Prediction On Peek", true);
    add_cb(sub_dt, "k33", "Anti-Prediction In Air");
    auto* sub_hs = add_sub_grp(&grp_0_0_4, "Hideshots");
    inline_kb(add_lbl(sub_hs, "Enable"), "k35", "Hideshots Key");
    auto* sl_uchg = add_sl(&grp_0_0_4, "k36", "Uncharge Delay", 0.0f, 11.0f, 0.0f, " ticks");
    sl_uchg->set_value_alias(0.0f, "Instant");
    sl_uchg->set_value_alias(11.0f, "Never");
    sl_uchg->set_desc_text("Delay before uncharging tickbase after stopping.");
    inline_kb(add_lbl(&grp_0_0_4, "Instant Recharge"), "k38", "Key");

    auto& grp_0_0_5 = g_groupboxes.emplace_back("Fake Ping");
    sub_0_0.add_groupbox(&grp_0_0_5, 1);
    inline_kb(add_lbl(&grp_0_0_5, "Enable"), "k40", "Enable Key");
    g_cmb_fp_type = add_cmb(&grp_0_0_5, "k41", "Type", {"Ideal", "Custom"});
    vis_fn([] { return g_cmb_fp_type && g_cmb_fp_type->selected_index() == 1; },
           add_sl(&grp_0_0_5, "k42", "Ping Amount", 0.0f, 200.0f, 100.0f, " ms"));

    // Col 2: Dormant Aimbot, Indicators (0x403CA90B, 0x403D0D1F)
    auto& grp_0_0_2 = g_groupboxes.emplace_back("Dormant Aimbot");
    sub_0_0.add_groupbox(&grp_0_0_2, 2);
    inline_kb(add_lbl(&grp_0_0_2, "Enable"), "k18", "Enable Key");
    auto* sl_dorm_t = add_sl(&grp_0_0_2, "k19", "Max Dormant Time", 0.0f, 501.0f, 501.0f, " ms");
    sl_dorm_t->set_value_alias(0.0f, "Infinite");
    sl_dorm_t->set_value_alias(501.0f, "Infinite");
    auto* sl_dorm_m = add_sl(&grp_0_0_2, "k20", "Max Misses", 0.0f, 11.0f, 11.0f, "");
    sl_dorm_m->set_value_alias(0.0f, "Infinite");
    sl_dorm_m->set_value_alias(11.0f, "Infinite");

    auto& grp_0_0_6 = g_groupboxes.emplace_back("Indicators");
    sub_0_0.add_groupbox(&grp_0_0_6, 2);
    add_mc(&grp_0_0_6, "k43", "Crosshair Indicators", {"Hideshots", "Doubletap", "Dormant Aimbot", "Autopeek", "Force Lethal", "Safepoint", "Body Lean Safepoint", "Force Min. Damage", "Force Hitchance", "Force Hitbox"});
    add_sl(&grp_0_0_6, "k44", "Indicator Offset", 0.0f, 40.0f, 20.0f, " px");
    add_cb(&grp_0_0_6, "k45", "Show Selection")
        ->set_desc_text("Displays currently active override selections.");
    add_cb(&grp_0_0_6, "k46", "Show Always On Keybinds");
    g_rage_subtabs.push_back(&sub_0_0);

    auto add_rage_weapon_subtab = [&](std::int32_t wpn_idx, const char* name, const char* pfx,
                                      render::WeaponIconId icon, bool add_to_sidebar = true) {
        auto& sub = g_subtabs.emplace_back(name);
        sub.set_auto_balance(false);
        sub.set_weapon_icon(icon);
        if (add_to_sidebar) {
            tab_0.add_subtab(&sub);
        }
        g_rage_subtabs.push_back(&sub);

        // Col 0: General, Targeting (0x403D3008, 0x403D3C75)
        auto& g0 = g_groupboxes.emplace_back("General");
        sub.add_groupbox(&g0, 0);
        auto* sl_fov = add_sl(&g0, (std::string(pfx) + "_fov").c_str(), "FOV", 0.0f, 180.0f, 180.0f, " deg");
        sl_fov->set_value_alias(180.0f, "Max");
        add_cmb(&g0, (std::string(pfx) + "_ts").c_str(), "Target selection", {"Crosshair", "Distance", "Health"});
        if (wpn_idx != 3 && wpn_idx != 4 && wpn_idx != 5) { // 0x403D3856: skip Deagle, Revolver, Pistols
            auto* cmb_as = add_cmb(&g0, (std::string(pfx) + "_as").c_str(), "Autoscope", {"Off", "On Hitchance Fail", "Always"});
            if (wpn_idx < 3) {
                cmb_as->set_selected_index(1);
            }
        }

        auto& g1 = g_groupboxes.emplace_back("Targeting");
        sub.add_groupbox(&g1, 0);
        auto* sl_hc = add_sl(&g1, (std::string(pfx) + "_hc").c_str(), "Hitchance", 0.0f, 100.0f, 50.0f, "%");
        sl_hc->set_value_alias(0.0f, "Off");
        if (wpn_idx < 3) { // 0x403D406B: Auto, Scout, AWP only
            auto* sl_nhc = add_sl(&g1, (std::string(pfx) + "_nhc").c_str(), "Noscope Hitchance", 0.0f, 100.0f, 0.0f, "%");
            sl_nhc->set_value_alias(0.0f, "Off");
        }
        if (wpn_idx != 1 && wpn_idx != 2) { // 0x403D45B5: skip Scout, AWP
            auto* sl_dhc = add_sl(&g1, (std::string(pfx) + "_dhc").c_str(), "Doubletap Hitchance", 0.0f, 100.0f, 0.0f, "%");
            sl_dhc->set_value_alias(0.0f, "Off");
        }
        add_cb(&g1, (std::string(pfx) + "_dyhc").c_str(), "Dynamic Hitchance");
        add_sl(&g1, (std::string(pfx) + "_dmg").c_str(), "Min. Damage", 0.0f, 100.0f, 25.0f, " HP");
        auto* cb_oaw = add_cb(&g1, (std::string(pfx) + "_oaw").c_str(), "Override Autowall Damage");
        vis_cb(cb_oaw, add_sl(&g1, (std::string(pfx) + "_aw").c_str(), "Autowall", 0.0f, 100.0f, 0.0f, " HP"));
        add_cb(&g1, (std::string(pfx) + "_sc").c_str(), "Scale Damage Based On HP");

        // Col 1: Hitbox Selection, Accuracy (0x403D5AC2 push 1, 0x403DA866 push 1)
        auto& g_hb = g_groupboxes.emplace_back("Hitbox Selection");
        sub.add_groupbox(&g_hb, 1);
        add_mc(&g_hb, (std::string(pfx) + "_hb").c_str(), "Hitboxes", {"Head", "Chest", "Arms", "Stomach", "Legs", "Feet"});
        add_mc(&g_hb, (std::string(pfx) + "_mp").c_str(), "Multipoints", {"Head", "Chest", "Arms", "Stomach", "Legs", "Feet"});
        auto* cb_omp = add_cb(&g_hb, (std::string(pfx) + "_omp").c_str(), "Override Max Multipoint Scale");
        vis_cb(cb_omp, add_sl(&g_hb, (std::string(pfx) + "_hms").c_str(), "Max Head Multipoint Scale", 0.0f, 100.0f, 70.0f, "%"));
        vis_cb(cb_omp, add_sl(&g_hb, (std::string(pfx) + "_bms").c_str(), "Max Body Multipoint Scale", 0.0f, 100.0f, 70.0f, "%"));
        add_mc(&g_hb, (std::string(pfx) + "_phb").c_str(), "Prefer Hitboxes", {"Head", "Chest", "Arms", "Stomach", "Legs", "Feet"});
        add_cb(&g_hb, (std::string(pfx) + "_il").c_str(), "Ignore Limbs If Moving");

        auto& g3 = g_groupboxes.emplace_back("Accuracy");
        sub.add_groupbox(&g3, 1);
        add_mc(&g3, (std::string(pfx) + "_ds").c_str(), "Delay Shot", {"Lethal", "Safe"});
        add_cb(&g3, (std::string(pfx) + "_ast").c_str(), "Autostop");
        auto* mc_opt = add_mc(&g3, (std::string(pfx) + "_opt").c_str(), "Options", {"Full Stop", "Stop Between Shots", "Early", "Dont Stop In Fire", "Delay Shot Until Fully Accurate", "Crouch", "In-Air"});
        mc_opt->set_indented(true);

        // Col 2: Safety, Target Overrides (0x403D873B push 2, 0x403DC0C3 push 2)
        auto& g2 = g_groupboxes.emplace_back("Safety");
        sub.add_groupbox(&g2, 2);
        add_cmb(&g2, (std::string(pfx) + "_sp").c_str(), "Safepoint", {"Normal", "Strict"});
        if (wpn_idx != 1 && wpn_idx != 2) { // 0x403D91C0: Second Doubletap Shot skipped for Scout/AWP
            add_mc(&g2, (std::string(pfx) + "_fsp").c_str(), "Force Safepoint States", {"In Air", "Jitter", "Second Doubletap Shot", "Unresolved", "On Peek", "On Enemy Peek", "Lethal", "On Enemy Shot"});
        } else {
            add_mc(&g2, (std::string(pfx) + "_fsp").c_str(), "Force Safepoint States", {"In Air", "Jitter", "Unresolved", "On Peek", "On Enemy Peek", "Lethal", "On Enemy Shot"});
        }
        add_mc(&g2, (std::string(pfx) + "_shb").c_str(), "Safe Hitboxes", {"Head", "Chest", "Arms", "Stomach", "Legs", "Feet"});

        auto& g4 = g_groupboxes.emplace_back("Target Overrides");
        sub.add_groupbox(&g4, 2);
        inline_kb(add_lbl(&g4, "Lethal Shot"), (std::string(pfx) + "_lsk").c_str(), "Force Lethal Shot Key");
        auto* sl_odmg = add_sl(&g4, (std::string(pfx) + "_odmg").c_str(), "Min. Damage", 0.0f, 101.0f, 25.0f, " HP");
        sl_odmg->set_value_alias(101.0f, "Lethal");
        inline_kb(sl_odmg, (std::string(pfx) + "_odmgk").c_str(), "Force Min. Damage Key");
        auto* mc_ohb = add_mc(&g4, (std::string(pfx) + "_ohb").c_str(), "Hitbox", {"Head", "Chest", "Arms", "Stomach", "Legs", "Feet"});
        inline_kb(mc_ohb, (std::string(pfx) + "_ohbk").c_str(), "Force Hitbox Key");
        inline_kb(add_lbl(&g4, "Safepoint"), (std::string(pfx) + "_ospk").c_str(), "Force Safepoint Key");
        inline_kb(add_lbl(&g4, "Body Lean Safepoint"), (std::string(pfx) + "_oblk").c_str(), "Force Body Lean Safepoint Key");
        auto* sl_ohc = add_sl(&g4, (std::string(pfx) + "_ohc").c_str(), "Hitchance", 0.0f, 100.0f, 50.0f, "%");
        inline_kb(sl_ohc, (std::string(pfx) + "_ohck").c_str(), "Force Hitchance Key");
    };

    add_rage_weapon_subtab(0, "Auto", "auto", render::WeaponIconId::scar20);
    add_rage_weapon_subtab(1, "Scout", "scout", render::WeaponIconId::ssg08);
    add_rage_weapon_subtab(2, "AWP", "awp", render::WeaponIconId::awp);
    add_rage_weapon_subtab(3, "Deagle", "deagle", render::WeaponIconId::deagle);
    add_rage_weapon_subtab(4, "Revolver", "r8", render::WeaponIconId::revolver);
    add_rage_weapon_subtab(5, "Pistols", "rpistol", render::WeaponIconId::glock);
    add_rage_weapon_subtab(6, "Other", "rother", render::WeaponIconId::taser);
    add_rage_weapon_subtab(7, "Zeus", "zeus", render::WeaponIconId::taser, false); // 0x403d2cde: i==7 skips add_subtab

    auto& sub_0_2 = g_subtabs.emplace_back("General");
    sub_0_2.set_auto_balance(false);
    tab_0.add_subtab(&sub_0_2);
    g_legit_subtabs.push_back(&sub_0_2);
    auto& grp_0_2_0 = g_groupboxes.emplace_back("General");
    sub_0_2.add_groupbox(&grp_0_2_0, 0);
    add_cb(&grp_0_2_0, "k83", "Enable");
    add_cb(&grp_0_2_0, "k84", "Resolver");
    auto& grp_0_2_1 = g_groupboxes.emplace_back("Visualization");
    sub_0_2.add_groupbox(&grp_0_2_1, 0);
    inline_cp(add_cb(&grp_0_2_1, "k85", "Visualize FOV"), "k86", "Color", {255, 255, 255, 100});
    inline_cp(add_cb(&grp_0_2_1, "k87", "Visualize Deadzone"), "k88", "Color", {255, 255, 255, 100});

    auto add_legit_weapon_subtab = [&](const char* name, const char* pfx, render::WeaponIconId icon) {
        auto& sub = g_subtabs.emplace_back(name);
        sub.set_auto_balance(false);
        sub.set_weapon_icon(icon);
        tab_0.add_subtab(&sub);
        g_legit_subtabs.push_back(&sub);

        auto& g0 = g_groupboxes.emplace_back("Weapon Configuration");
        sub.add_groupbox(&g0, 0);
        auto* cmb_cfg = add_cmb(&g0, (std::string("leg_") + pfx + "_cfg").c_str(), "Current Config", {"General"});
        auto* cb_ov = add_cb(&g0, (std::string("leg_") + pfx + "_ov").c_str(), "Override General Config");
        vis_cmb_nz(cmb_cfg, cb_ov);

        auto& g1 = g_groupboxes.emplace_back("Humanization");
        sub.add_groupbox(&g1, 0);
        add_cb(&g1, (std::string("leg_") + pfx + "_eh").c_str(), "Extra Humanization");
        add_cb(&g1, (std::string("leg_") + pfx + "_sm").c_str(), "Sync Aim To Mouse");
        auto* sl_sp = add_sl(&g1, (std::string("leg_") + pfx + "_sp").c_str(), "Speed (Pitch)", 0.0f, 100.0f, 20.0f, "%");
        sl_sp->set_value_alias(100.0f, "Instant");
        auto* sl_sy = add_sl(&g1, (std::string("leg_") + pfx + "_sy").c_str(), "Speed (Yaw)", 0.0f, 100.0f, 20.0f, "%");
        sl_sy->set_value_alias(100.0f, "Instant");
        auto* sl_lt = add_sl(&g1, (std::string("leg_") + pfx + "_lt").c_str(), "Limit Max. Target Time", 0.0f, 4.0f, 0.0f, "s");
        sl_lt->set_value_alias(0.0f, "Off");
        add_sl(&g1, (std::string("leg_") + pfx + "_rp").c_str(), "Recoil Compensation (Pitch)", 0.0f, 125.0f, 0.0f, "%");
        add_sl(&g1, (std::string("leg_") + pfx + "_ry").c_str(), "Recoil Compensation (Yaw)", 0.0f, 125.0f, 0.0f, "%");
        auto* sl_ra = add_sl(&g1, (std::string("leg_") + pfx + "_ra").c_str(), "RCS after", 0.0f, 10.0f, 0.0f, " shots");
        sl_ra->set_value_alias(0.0f, "Instant");
        add_cb(&g1, (std::string("leg_") + pfx + "_sr").c_str(), "Standalone Recoil Control");

        auto& g2 = g_groupboxes.emplace_back("General");
        sub.add_groupbox(&g2, 1);
        auto* mc_act = add_mc(&g2, (std::string("leg_") + pfx + "_act").c_str(), "Activation Conditions", {"On Key", "On Shot", "Always On"});
        auto* lbl_ak = add_lbl(&g2, "Activation Key");
        inline_kb(lbl_ak, (std::string("leg_") + pfx + "_ak").c_str(), "Key", 0, KeybindMode::off, false, true);
        vis_mc_bit(mc_act, 0, lbl_ak);
        add_mc(&g2, (std::string("leg_") + pfx + "_dis").c_str(), "Disable If...", {"Flashed", "Smoked", "Jumping"});

        auto& g3 = g_groupboxes.emplace_back("Targeting");
        sub.add_groupbox(&g3, 1);
        add_sl(&g3, (std::string("leg_") + pfx + "_fov").c_str(), "Max. Fov", 0.0f, 25.0f, 3.0f, " deg");
        add_sl(&g3, (std::string("leg_") + pfx + "_dfov").c_str(), "Deadzone Fov", 0.0f, 10.0f, 0.0f, " deg");
        add_cb(&g3, (std::string("leg_") + pfx + "_3d").c_str(), "3D Fov");
        auto* sl_rt = add_sl(&g3, (std::string("leg_") + pfx + "_rt").c_str(), "Reaction Time", 0.0f, 2000.0f, 0.0f, " ms");
        sl_rt->set_value_alias(0.0f, "Off");
        auto* sl_sw = add_sl(&g3, (std::string("leg_") + pfx + "_sw").c_str(), "Target Switch Time", 0.0f, 2000.0f, 0.0f, " ms");
        sl_sw->set_value_alias(0.0f, "Instant");

        auto& g4 = g_groupboxes.emplace_back("Triggerbot");
        sub.add_groupbox(&g4, 2);
        inline_kb(add_lbl(&g4, "Activation Key"), (std::string("leg_") + pfx + "_tk").c_str(), "Key", 0, KeybindMode::off, false, true);
        add_cb(&g4, (std::string("leg_") + pfx + "_mag").c_str(), "Magnet");
        add_mc(&g4, (std::string("leg_") + pfx + "_thb").c_str(), "Available Hitboxes", {"Head", "Chest", "Pelvis"});
        auto* cmb_stw = add_cmb(&g4, (std::string("leg_") + pfx + "_stw").c_str(), "Shoot Through Walls", {"Off", "When Partly Visible", "On Key", "Always"});
        auto* kb_stw = inline_kb(cmb_stw, (std::string("leg_") + pfx + "_stwk").c_str(), "Key");
        vis_cmb_eq(cmb_stw, 2, kb_stw);
        add_sl(&g4, (std::string("leg_") + pfx + "_thc").c_str(), "Hitchance", 0.0f, 100.0f, 50.0f, "%");
        auto* sl_ms = add_sl(&g4, (std::string("leg_") + pfx + "_ms").c_str(), "Max shots", 0.0f, 16.0f, 16.0f, " shots");
        sl_ms->set_value_alias(16.0f, "Infinite");

        auto& g5 = g_groupboxes.emplace_back("Hitboxes");
        sub.add_groupbox(&g5, 2);
        add_mc(&g5, (std::string("leg_") + pfx + "_hb").c_str(), "Available Hitboxes", {"Head", "Chest", "Pelvis"});
        add_cmb(&g5, (std::string("leg_") + pfx + "_pri").c_str(), "Priority", {"Head", "Chest", "Pelvis", "Closest"});
    };

    add_legit_weapon_subtab("Rifles", "rifles", render::WeaponIconId::ak47);
    add_legit_weapon_subtab("Pistols", "pistols", render::WeaponIconId::usp_silencer);
    add_legit_weapon_subtab("SMGs", "smgs", render::WeaponIconId::p90);
    add_legit_weapon_subtab("Shotguns", "shotguns", render::WeaponIconId::nova);
    add_legit_weapon_subtab("Snipers", "snipers", render::WeaponIconId::awp);
    add_legit_weapon_subtab("LMGs", "lmgs", render::WeaponIconId::negev);
    cur_section = ConfigBinding::Section::antiaim;
    auto& tab_1 = g_tabs.emplace_back("Antiaim", "B", render::MenuIconId::antiaim_tab);
    g_window.add_tab(&tab_1);
    g_tab_antiaim = &tab_1;
    auto& sub_1_0 = g_subtabs.emplace_back("Main");
    sub_1_0.set_auto_balance(false);
    tab_1.add_subtab(&sub_1_0);

    // Col 0: General, Manual (with nested Visualization)
    auto& grp_1_0_0 = g_groupboxes.emplace_back("General");
    sub_1_0.add_groupbox(&grp_1_0_0, 0);
    inline_kb(add_lbl(&grp_1_0_0, "Enable"), "k264", "Enable Key");
    add_mc(&grp_1_0_0, "k265", "Disable States", {"Freezetime", "No Enemies Alive"});
    add_cb(&grp_1_0_0, "k266", "Anti Knife");
    add_cb(&grp_1_0_0, "k267", "Ladder Antiaim");
    auto* cb_flm = add_cb(&grp_1_0_0, "k268", "Fast Ladder Move");
    cb_flm->set_indented(true);
    inline_kb(add_lbl(&grp_1_0_0, "Fakeduck"), "k270", "Fakeduck Key");
    add_cmb(&grp_1_0_0, "k271", "Leg Slide", {"Neutral", "Never", "Always", "Jitter", "Clear"});
    inline_kb(add_lbl(&grp_1_0_0, "Lock Angle"), "k273", "Lock Angle Key");

    auto& grp_1_0_1 = g_groupboxes.emplace_back("Manual");
    sub_1_0.add_groupbox(&grp_1_0_1, 0);
    inline_kb(add_lbl(&grp_1_0_1, "Left"), "k275", "Left Key", 0, KeybindMode::toggle, true);
    inline_kb(add_lbl(&grp_1_0_1, "Back"), "k277", "Back Key", 0, KeybindMode::toggle, true);
    inline_kb(add_lbl(&grp_1_0_1, "Right"), "k279", "Right Key", 0, KeybindMode::toggle, true);
    add_cb(&grp_1_0_1, "k280", "Disable Jitter");
    add_cb(&grp_1_0_1, "k281", "Disable Rotate");
    inline_kb(add_lbl(&grp_1_0_1, "Invert Desync"), "k283", "Invert Desync Key");
    inline_kb(add_lbl(&grp_1_0_1, "Invert Body Lean"), "k285", "Invert Body Lean Key");
    auto* sub_aa_vis = add_sub_grp(&grp_1_0_1, "Visualization");
    inline_cp(add_cb(sub_aa_vis, "k286", "Manual"), "k287", "Manual Color");
    inline_cp(add_cb(sub_aa_vis, "k288", "Desync Side"), "k289", "Desync Side Color", {40, 186, 235, 255});
    add_cb(sub_aa_vis, "k290", "Draw While Scoped");

    // One editor selection controls both columns. The runtime selects its own profile.
    auto& angles = g_groupboxes.emplace_back("Angles");
    sub_1_0.add_groupbox(&angles, 1);
    g_aa_state_builder = add_cmb(&angles, "k313", "State Builder",
        std::vector<std::string>(kAntiAimStates.begin(), kAntiAimStates.end()));

    auto& grp_1_0_2 = g_groupboxes.emplace_back("Fakelag");
    sub_1_0.add_groupbox(&grp_1_0_2, 2);
    add_sl(&grp_1_0_2, "k291", "Amount", 0.0f, 15.0f, 6.0f, " ticks");
    add_cb(&grp_1_0_2, "k292", "Break Lag Compensation");

    auto& desync = g_groupboxes.emplace_back("Desync");
    sub_1_0.add_groupbox(&desync, 2);
    vis_fn([] {
        const auto* toggle = g_aa_profiles[g_aa_state_builder->selected_index()].override_cb;
        return toggle && !toggle->checked();
    }, add_lbl(&desync, "Enable Override Global in Angles"));

    for (std::size_t i = 0; i < g_aa_profiles.size(); ++i) {
        auto& st = g_aa_profiles[i];
        const std::string id = "aa_s" + std::to_string(i);
        const std::string prefix = id + "_";
        // JSON uses full labels as keys. The UI hides the suffix after '#'.
        const std::string suffix = i == 0 ? "" : "#" + id;
        if (i == 0) {
            st.yaw_offset = add_sl(&angles, "k295", "Yaw Add", -180.0f, 180.0f, 0.0f, " deg");
            auto* rotate = add_cb(&angles, "k296", "Rotate");
            vis_cmb_eq(g_aa_state_builder, 0, rotate);
            vis_cmb_eq(g_aa_state_builder, 0, add_sl(&angles, "k297", "Rotate Range", 0.0f, 360.0f, 90.0f, " deg"), rotate);
            vis_cmb_eq(g_aa_state_builder, 0, add_sl(&angles, "k298", "Rotate Speed", 0.0f, 100.0f, 50.0f, "%"), rotate);
            st.modifier = add_cmb(&angles, "k299", "Jitter Mode", {"None", "Static", "Random"});
            st.jitter_type = add_cmb(&angles, "k300", "Jitter Type", {"Offset", "Center", "3-Way", "5-Way"});
            st.degree = add_sl(&angles, "k301", "Jitter Add", -180.0f, 180.0f, 0.0f, " deg");
        } else {
            st.override_cb = add_cb(&angles, (prefix + "override").c_str(), ("Override Global" + suffix).c_str());
            st.yaw_offset = add_sl(&angles, (prefix + "yaw").c_str(), ("Yaw Offset" + suffix).c_str(), -180.0f, 180.0f, 0.0f, " deg");
            st.add_yaw = add_cb(&angles, (prefix + "add_yaw").c_str(), ("Add Yaw Left / Right" + suffix).c_str());
            st.add_yaw_left = add_sl(&angles, (prefix + "yaw_left").c_str(), ("Yaw Left" + suffix).c_str(), -180.0f, 180.0f, 0.0f, " deg");
            st.add_yaw_right = add_sl(&angles, (prefix + "yaw_right").c_str(), ("Yaw Right" + suffix).c_str(), -180.0f, 180.0f, 0.0f, " deg");
            st.modifier = add_cmb(&angles, (prefix + "modifier").c_str(), ("Modifier" + suffix).c_str(), {"Off", "Jitter", "Random", "Ways", "Rotate", "Skitter"});
            st.degree = add_sl(&angles, (prefix + "degree").c_str(), ("Modifier Degree" + suffix).c_str(), 0.0f, 180.0f, 0.0f, " deg");
            st.delay_mode = add_cmb(&angles, (prefix + "delay_mode").c_str(), ("Delay Mode" + suffix).c_str(), {"Static", "Random", "Fluctuate"});
            st.delay_range = add_cb(&angles, (prefix + "delay_range").c_str(), ("Delay Range" + suffix).c_str());
            st.delay = add_sl(&angles, (prefix + "delay").c_str(), ("Delay" + suffix).c_str(), 1.0f, 16.0f, 1.0f, " ticks");
            st.delay_from = add_sl(&angles, (prefix + "delay_from").c_str(), ("Delay From" + suffix).c_str(), 1.0f, 16.0f, 1.0f, " ticks");
            st.delay_to = add_sl(&angles, (prefix + "delay_to").c_str(), ("Delay To" + suffix).c_str(), 1.0f, 16.0f, 1.0f, " ticks");
        }

        const std::string side_key = i == 0 ? "k315" : prefix + "side";
        const std::string default_key = i == 0 ? "k316" : prefix + "default_side";
        const std::string left_key = i == 0 ? "k317" : prefix + "left";
        const std::string right_key = i == 0 ? "k318" : prefix + "right";
        st.side = add_cmb(&desync, side_key.c_str(), ("Side" + suffix).c_str(),
                          {"None", "Left", "Right", "Jitter", "Peek Fake", "Peek Real", "Body Sway"});
        st.default_side = add_cmb(&desync, default_key.c_str(), ("Default Side" + suffix).c_str(), {"Left", "Right"});
        st.left_amt = add_sl(&desync, left_key.c_str(), ("Left Amount" + suffix).c_str(), 0.0f, 100.0f, 100.0f, "%");
        st.right_amt = add_sl(&desync, right_key.c_str(), ("Right Amount" + suffix).c_str(), 0.0f, 100.0f, 100.0f, "%");
        if (i != 0) {
            st.body_yaw = add_cb(&desync, (prefix + "body_yaw").c_str(), ("Body Yaw" + suffix).c_str(), true);
            st.body_jitter = add_cb(&desync, (prefix + "body_jitter").c_str(), ("Body Yaw Jitter" + suffix).c_str());
            st.left_limit = add_sl(&desync, (prefix + "left_limit").c_str(), ("Body Yaw Left Limit" + suffix).c_str(), 0.0f, 60.0f, 60.0f, " deg");
            st.right_limit = add_sl(&desync, (prefix + "right_limit").c_str(), ("Body Yaw Right Limit" + suffix).c_str(), 0.0f, 60.0f, 60.0f, " deg");
        }
    }

    add_cmb(&angles, "k293", "Pitch", {"None", "Down", "Up", "Zero", "Jitter"});
    add_cmb(&angles, "k294", "Yaw Base", {"None", "Viewangle", "At Target (Crosshair)", "At Target (Distance)", "Velocity"});
    auto* cmb_bl = add_cmb(&angles, "k302", "Body Lean", {"None", "Static", "Static Jitter", "Random Jitter", "Sway"});
    vis_cmb_nz(cmb_bl, add_sl(&angles, "k303", "Body Lean Value", -50.0f, 50.0f, 0.0f, " deg"));
    vis_cmb_nz(cmb_bl, add_sl(&angles, "k304", "Body Lean Jitter", 0.0f, 100.0f, 0.0f, "%"));
    vis_cmb_nz(cmb_bl, add_cb(&angles, "k305", "Moving Body Lean"));

    add_cb(&desync, "k319", "Anti Bruteforce");
    add_cmb(&desync, "k320", "On Shot", {"Off", "Opposite", "Same Side", "Random"});

    auto& grp_1_0_6 = g_groupboxes.emplace_back("Auto Direction");
    sub_1_0.add_groupbox(&grp_1_0_6, 2);
    inline_kb(add_lbl(&grp_1_0_6, "Enable"), "k322", "Enable Key");
    add_mc(&grp_1_0_6, "k323", "States", {"Stand", "Move", "Air"});
    add_cmb(&grp_1_0_6, "k324", "Target Selection", {"Crosshair", "Distance", "Health"});
    add_cb(&grp_1_0_6, "k325", "Disable Jitter");
    add_cb(&grp_1_0_6, "k326", "Disable Rotate");
    cur_section = ConfigBinding::Section::visuals;
    auto& tab_2 = g_tabs.emplace_back("Visuals", "C", render::MenuIconId::visuals_tab);
    g_window.add_tab(&tab_2);
    auto& sub_2_0 = g_subtabs.emplace_back("ESP");
    sub_2_0.set_auto_balance(false);
    tab_2.add_subtab(&sub_2_0);

    // Col 0: Players (0x403F2250)
    auto& grp_2_0_0 = g_groupboxes.emplace_back("Players");
    sub_2_0.add_groupbox(&grp_2_0_0, 0);
    g_row_players_team = add_row(&grp_2_0_0, "k327", "Button Row", {"Enemy", "Friendly"});
    inline_kb(add_lbl(&grp_2_0_0, "Enable"), "k329", "Enable Key");
    g_players_vis_only = add_cb(&grp_2_0_0, "k330", "Visible Only");
    add_cb(&grp_2_0_0, "k331", "Radar");
    auto* cmb_tr = add_cmb(&grp_2_0_0, "k332", "Tracers", {"Off", "Top", "Crosshair", "Bottom"});
    inline_cp(cmb_tr, "k333", "Color", {220, 220, 220, 150});
    inline_cp(add_lbl(&grp_2_0_0, "Background Frame"), "k335", "Background Frame Color", {45, 45, 45, 170});
    auto* cb_name = add_cb(&grp_2_0_0, "k336", "Name");
    inline_cp(cb_name, "k337", "Name Color");
    auto* mc_hp = add_mc(&grp_2_0_0, "k338", "Health", {"Bar", "Text", "Hide When Full HP"});
    inline_cp(mc_hp, "k339", "Empty", {200, 50, 30, 255}, false);
    inline_cp(mc_hp, "k340", "Full", {200, 245, 45, 255}, false);
    auto* cmb_wpn = add_cmb(&grp_2_0_0, "k341", "Active Weapon", {"Off", "Text", "Icon"});
    inline_cp(cmb_wpn, "k342", "Weapon Color");
    vis_cmb_eq(cmb_wpn, 2, add_sl(&grp_2_0_0, "k343", "Weapon Icon Size", 0.0f, 100.0f, 45.0f, "%"));
    vis_cmb_nz(cmb_wpn, add_cb(&grp_2_0_0, "k344", "Always Show Primary", true));
    auto* mc_ammo = add_mc(&grp_2_0_0, "k345", "Ammo", {"Bar", "Text"});
    inline_cp(mc_ammo, "k346", "Ammo Color");
    auto* cmb_gren = add_cmb(&grp_2_0_0, "k347", "Show Grenades", {"Off", "Bottom", "Top"});
    inline_cp(cmb_gren, "k348", "Show Grenades Color");
    vis_cmb_nz(cmb_gren, add_sl(&grp_2_0_0, "k349", "Grenade Icon Size", 0.0f, 100.0f, 12.0f, " px"));
    auto* cb_aiml = add_cb(&grp_2_0_0, "k350", "Aim Lines");
    inline_cp(cb_aiml, "k351", "Aim Lines Color", {255, 255, 255, 255}, false);
    auto* mc_flags = add_mc(&grp_2_0_0, "k352", "Flags", {"Armor", "Money", "Ping", "Bomb", "Defuser", "Scope", "Reload", "Is Shifting Tickbase", "ESP Oneway", "Has Zeus", "Distance", "Lag Compensation", "Fake Duck"});
    inline_cp(mc_flags, "k353", "Default");
    inline_cp(mc_flags, "k354", "Highlight", {223, 154, 164, 255});
    auto* cb_skel = add_cb(&grp_2_0_0, "k355", "Skeleton");
    inline_cp(cb_skel, "k356", "Skeleton Color");
    auto* cb_hskel = add_cb(&grp_2_0_0, "k357", "History Skeleton");
    inline_cp(cb_hskel, "k358", "History Skeleton Color");
    g_cb_dir_arrows = add_cb(&grp_2_0_0, "k359", "Direction Arrows");
    inline_cp(g_cb_dir_arrows, "k360", "Direction Arrows Color");
    auto* cb_arr_info = add_cb(&grp_2_0_0, "k361", "ESP Info");
    cb_arr_info->set_indented(true);
    vis_cb(g_cb_dir_arrows, cb_arr_info);
    auto* cb_arr_off = add_cb(&grp_2_0_0, "k362", "Only Offscreen");
    cb_arr_off->set_indented(true);
    vis_cb(g_cb_dir_arrows, cb_arr_off);
    g_cb_world_arrows = add_cb(&grp_2_0_0, "k363", "World");
    g_cb_world_arrows->set_indented(true);
    vis_cb(g_cb_dir_arrows, g_cb_world_arrows);
    vis_cb(g_cb_dir_arrows, inline_cp(g_cb_world_arrows, "k364", "World Arrows Color"));
    vis_cb(g_cb_dir_arrows, add_sl(&grp_2_0_0, "k365", "Distance", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(g_cb_dir_arrows, add_sl(&grp_2_0_0, "k366", "Size", 0.0f, 32.0f, 10.0f, " px"));
    auto* sl_wsz = add_sl(&grp_2_0_0, "k367", "World Size", 0.0f, 32.0f, 10.0f, " px");
    vis_fn([] { return g_cb_dir_arrows && g_cb_dir_arrows->checked() && g_cb_world_arrows && g_cb_world_arrows->checked(); }, sl_wsz);

    // Col 1: Models (0x403F97DF)
    auto& grp_2_0_1 = g_groupboxes.emplace_back("Models");
    sub_2_0.add_groupbox(&grp_2_0_1, 1);
    g_row_models = add_row(&grp_2_0_1, "k368", "Button Row", {"Local", "Enemy", "Friendly"});
    g_cb_mdl_enable = add_cb(&grp_2_0_1, "k369", "Enable");
    g_mdl_disable_occ = add_cb(&grp_2_0_1, "k370", "Disable Occlusion");
    g_mdl_type_local = add_cmb(&grp_2_0_1, "k371", "Type", {"Model", "Attachment", "Desync Model", "Glow"});
    g_mdl_type_enemy = add_cmb(&grp_2_0_1, "k372", "Type", {"Model", "Attachment", "History", "Hit Model", "Ragdoll", "Glow"});
    g_mdl_type_friendly = add_cmb(&grp_2_0_1, "k373", "Type", {"Model", "Attachment", "Glow"});
    g_mdl_interp = add_cb(&grp_2_0_1, "k374", "Interpolate Position");
    g_mdl_recent_hit = add_cb(&grp_2_0_1, "k375", "Only Show Most Recent Hit");
    g_mdl_expiry = add_sl(&grp_2_0_1, "k376", "Expiry Time", 1.0f, 10.0f, 2.0f, "s");
    g_mdl_glow_style = add_cmb(&grp_2_0_1, "k377", "Style", {"Off", "Default", "Rim 3D", "Edge Highlight", "Edge Highlight Pulse"});
    g_mdl_glow_col = inline_cp(g_mdl_glow_style, "k378", "Color");
    g_mdl_mat_style = add_cmb(&grp_2_0_1, "k379", "Style", {"Off", "Textured", "Flat", "Contour", "Bubble", "Glass", "Chrome"});
    g_lbl_mdl_color = add_lbl(&grp_2_0_1, "Color");
    g_mdl_mat_always.push_back(g_lbl_mdl_color);
    g_cp_mdl_color = inline_cp(g_lbl_mdl_color, "k381", "Color");
    g_cb_mdl_xqz = add_cb(&grp_2_0_1, "k382", "Show Through Walls");
    g_mdl_mat_always.push_back(g_cb_mdl_xqz);
    g_cp_mdl_xqz = inline_cp(g_cb_mdl_xqz, "k383", "Color");
    g_sl_mdl_refl = add_sl(&grp_2_0_1, "k384", "Reflectivity", 0.0f, 100.0f, 0.0f, "%");
    g_sl_mdl_refl->set_value_alias(0.0f, "Off");
    g_mdl_mat_always.push_back(g_sl_mdl_refl);
    g_cp_mdl_refl = inline_cp(g_sl_mdl_refl, "k385", "Color");
    g_sl_mdl_pearl = add_sl(&grp_2_0_1, "k386", "Pearlescence", -100.0f, 100.0f, 0.0f, "%");
    g_sl_mdl_pearl->set_value_alias(0.0f, "Off");
    g_mdl_mat_always.push_back(g_sl_mdl_pearl);
    g_sl_mdl_shine = add_sl(&grp_2_0_1, "k387", "Shine", 0.0f, 100.0f, 0.0f, "%");
    g_sl_mdl_shine->set_value_alias(0.0f, "Off");
    g_mdl_mat_always.push_back(g_sl_mdl_shine);
    g_cp_mdl_shine = inline_cp(g_sl_mdl_shine, "k388", "Color", {255, 255, 255, 255}, false);
    g_sl_mdl_rim = add_sl(&grp_2_0_1, "k389", "Rim", 0.0f, 100.0f, 0.0f, "%");
    g_sl_mdl_rim->set_value_alias(0.0f, "Off");
    g_mdl_mat_always.push_back(g_sl_mdl_rim);
    g_cb_mdl_glow_ov = add_cb(&grp_2_0_1, "k390", "Add Glow Overlay");
    g_mdl_mat_always.push_back(g_cb_mdl_glow_ov);
    g_cp_mdl_glow_ov = inline_cp(g_cb_mdl_glow_ov, "k391", "Color");

    // Col 2: Items (0x403FEC11)
    auto& grp_2_0_2 = g_groupboxes.emplace_back("Items");
    sub_2_0.add_groupbox(&grp_2_0_2, 2);
    auto* cmb_dw = add_cmb(&grp_2_0_2, "k392", "Dropped Weapons", {"Off", "Text", "Icon"});
    inline_cp(cmb_dw, "k393", "Dropped Weapons Color");
    vis_cmb_eq(cmb_dw, 2, add_sl(&grp_2_0_2, "k394", "Weapon Icon Size", 0.0f, 100.0f, 45.0f, "%"));
    auto* mc_iammo = add_mc(&grp_2_0_2, "k395", "Show Ammo", {"Text", "Bar"});
    vis_mc_bit(mc_iammo, 1, inline_cp(mc_iammo, "k396", "Ammo Bar Color"));
    vis_mc_bit(mc_iammo, 0, inline_cp(mc_iammo, "k397", "Ammo Text Color"));
    auto* mc_bomb = add_mc(&grp_2_0_2, "k398", "Bomb Info", {"Screen", "World"});
    inline_cp(mc_bomb, "k399", "Bomb Info Color");
    auto* cb_def = add_cb(&grp_2_0_2, "k400", "Dropped Defuser");
    inline_cp(cb_def, "k401", "Dropped Defuser Color");
    g_cb_gren_proj = add_cb(&grp_2_0_2, "k402", "Grenade Projectiles");
    inline_cp(g_cb_gren_proj, "k403", "Friendly");
    inline_cp(g_cb_gren_proj, "k404", "Enemy");
    g_cb_gren_danger = add_cb(&grp_2_0_2, "k405", "Danger Warning");
    g_cb_gren_danger->set_indented(true);
    inline_cp(g_cb_gren_danger, "k406", "Danger Warning Color", {255, 255, 255, 255}, false);
    inline_cp(g_cb_gren_danger, "k407", "Path");
    auto* cb_fire_ov = add_cb(&grp_2_0_2, "k408", "Fire Outline");
    inline_cp(cb_fire_ov, "k409", "Friendly");
    inline_cp(cb_fire_ov, "k410", "Enemy");

    auto& sub_2_1 = g_subtabs.emplace_back("View");
    sub_2_1.set_auto_balance(false);
    tab_2.add_subtab(&sub_2_1);

    // Col 0: General (with nested Viewmodel Offsets)
    auto& grp_2_1_0 = g_groupboxes.emplace_back("General");
    sub_2_1.add_groupbox(&grp_2_1_0, 0);
    add_sl(&grp_2_1_0, "k411", "Render FOV Add", -10.0f, 50.0f, 0.0f, " deg");
    add_sl(&grp_2_1_0, "k412", "Viewmodel FOV Add", -50.0f, 50.0f, 0.0f, " deg");
    auto* sub_vm_off = add_sub_grp(&grp_2_1_0, "Viewmodel Offsets");
    add_sl(sub_vm_off, "k413", "X Add", -10.0f, 10.0f, 0.0f, "");
    add_sl(sub_vm_off, "k414", "Y Add", -10.0f, 10.0f, 0.0f, "");
    add_sl(sub_vm_off, "k415", "Z Add", -10.0f, 10.0f, 0.0f, "");
    add_sl(sub_vm_off, "k416", "Roll add", -180.0f, 180.0f, 0.0f, " deg");
    add_cb(&grp_2_1_0, "k417", "Force Viewmodel In Scope");
    auto* sl_ar = add_sl(&grp_2_1_0, "k418", "Aspect Ratio", 0.0f, 500.0f, 0.0f, "%");
    sl_ar->set_value_alias(0.0f, "Default");
    add_cb(&grp_2_1_0, "k419", "Shift Zoom Level");
    add_sl(&grp_2_1_0, "k420", "Zoom FOV", -50.0f, 50.0f, 0.0f, " deg");
    add_cb(&grp_2_1_0, "k421", "Switch knife side");

    // Col 1: Thirdperson, Viewmodel Mods, Weather
    auto& grp_2_1_1 = g_groupboxes.emplace_back("Thirdperson");
    sub_2_1.add_groupbox(&grp_2_1_1, 1);
    inline_kb(add_lbl(&grp_2_1_1, "Enable"), "k423", "Enable Key");
    add_sl(&grp_2_1_1, "k424", "Distance", 0.0f, 200.0f, 120.0f, "");
    add_sl(&grp_2_1_1, "k425", "Transparency When Scoped", 0.0f, 100.0f, 50.0f, "%");

    auto& grp_2_1_2 = g_groupboxes.emplace_back("Viewmodel Mods");
    sub_2_1.add_groupbox(&grp_2_1_2, 1);
    g_cmb_arm_chams = add_cmb(&grp_2_1_2, "k428", "Arm Chams", {"Off", "Textured", "Flat", "Glow", "Bubble", "Glass", "Chrome", "Swish"});
    vis_cmb_eq(g_cmb_arm_chams, 3, inline_cp(g_cmb_arm_chams, "k429", "Glow Color"));
    inline_cp(g_cmb_arm_chams, "k430", "Color");
    vis_cmb_nz(g_cmb_arm_chams, add_sl(&grp_2_1_2, "k431", "Fracture", 0.0f, 100.0f, 0.0f, ""));
    vis_cmb_nz(g_cmb_arm_chams, add_sl(&grp_2_1_2, "k432", "See-Through", 0.0f, 100.0f, 0.0f, ""));
    g_cmb_wpn_chams = add_cmb(&grp_2_1_2, "k433", "Weapon Chams", {"Off", "Textured", "Flat", "Glow", "Bubble", "Glass", "Chrome", "Swish"});
    vis_cmb_eq(g_cmb_wpn_chams, 3, inline_cp(g_cmb_wpn_chams, "k434", "Glow Color"));
    inline_cp(g_cmb_wpn_chams, "k435", "Color");
    vis_cmb_nz(g_cmb_wpn_chams, add_sl(&grp_2_1_2, "k436", "Fracture", 0.0f, 100.0f, 0.0f, ""));
    vis_cmb_nz(g_cmb_wpn_chams, add_sl(&grp_2_1_2, "k437", "See-Through", 0.0f, 100.0f, 0.0f, ""));

    auto& grp_2_1_3 = g_groupboxes.emplace_back("Weather");
    sub_2_1.add_groupbox(&grp_2_1_3, 1);
    auto* cmb_wx = add_cmb(&grp_2_1_3, "k438", "Type", {"Off", "Rain", "Rainstorm", "Snow", "Ash"});
    vis_cmb_nz(cmb_wx, add_sl(&grp_2_1_3, "k439", "Density", 0.0f, 100.0f, 50.0f, "%"));

    // Col 2: Removals (with nested Performance), Color Correction
    auto& grp_2_1_4 = g_groupboxes.emplace_back("Removals");
    sub_2_1.add_groupbox(&grp_2_1_4, 2);
    add_cb(&grp_2_1_4, "k440", "Scope Arc");
    g_cmb_smoke = add_cmb(&grp_2_1_4, "k441", "Smoke", {"Off", "Wireframe", "Full", "Translucent"});
    vis_fn([] {
        return g_cmb_smoke && g_cmb_smoke->selected_index() != 0 &&
               g_cmb_smoke->selected_index() != 2;
    }, inline_cp(g_cmb_smoke, "k442", "Smoke Color", {193, 154, 164, 255}, false));
    add_cb(&grp_2_1_4, "k443", "Visual Recoil");
    add_cb(&grp_2_1_4, "k444", "Bob & Sway");
    auto* sl_flash = add_sl(&grp_2_1_4, "k445", "Flash Removal", 0.0f, 100.0f, 0.0f, "%");
    sl_flash->set_value_alias(0.0f, "Off");
    sl_flash->set_value_alias(100.0f, "Full");
    add_cb(&grp_2_1_4, "k446", "Zoom Animation");
    add_cb(&grp_2_1_4, "k447", "Decals");
    add_cb(&grp_2_1_4, "k448", "Blood Spray");
    add_cb(&grp_2_1_4, "k449", "Ragdolls");
    auto* sub_perf = add_sub_grp(&grp_2_1_4, "Performance");
    add_cb(sub_perf, "k450", "Postprocessing");
    add_cb(sub_perf, "k451", "Fog");

    auto& grp_2_1_5 = g_groupboxes.emplace_back("Color Correction");
    sub_2_1.add_groupbox(&grp_2_1_5, 2);
    auto* cb_cc = add_cb(&grp_2_1_5, "k452", "Enable");
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k453", "Red", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k454", "Green", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k455", "Blue", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k456", "Yellow", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k457", "Mono", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k458", "Saturation", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_cc, add_sl(&grp_2_1_5, "k459", "Ghost", 0.0f, 100.0f, 50.0f, "%"));

    auto& sub_2_2 = g_subtabs.emplace_back("Other");
    sub_2_2.set_auto_balance(false);
    tab_2.add_subtab(&sub_2_2);

    // Col 0: General, Bullet Tracers
    auto& grp_2_2_0 = g_groupboxes.emplace_back("General");
    sub_2_2.add_groupbox(&grp_2_2_0, 0);
    g_cb_gp_enable = add_cb(&grp_2_2_0, "k460", "Grenade Prediction");
    inline_cp(g_cb_gp_enable, "k461", "Path", {255, 255, 255, 244});
    inline_cp(g_cb_gp_enable, "k462", "Impacts");
    g_cb_gp_radius = add_cb(&grp_2_2_0, "k463", "Impact Radius#Grenade Prediction");
    g_cb_gp_radius->set_indented(true);
    inline_cp(g_cb_gp_radius, "k464", "Impact Radius Color#Grenade Prediction", {255, 255, 255, 244});
    auto* cb_imp = add_cb(&grp_2_2_0, "k465", "Show Impacts");
    inline_cp(cb_imp, "k466", "Client", {193, 154, 164, 255});
    inline_cp(cb_imp, "k467", "Server", {40, 186, 235, 255});
    add_cb(&grp_2_2_0, "k468", "Preserve Killfeed");
    auto* cmb_scope = add_cmb(&grp_2_2_0, "k469", "Scope Type", {"Default", "Static", "1.6", "Minimalist"});
    vis_cmb_nz(cmb_scope, inline_cp(cmb_scope, "k470", "Scope Color", {0, 0, 0, 255}));
    vis_cmb_nz(cmb_scope, add_sl(&grp_2_2_0, "k471", "Scope Length", 0.0f, 100.0f, 20.0f, " px"));
    vis_cmb_nz(cmb_scope, add_sl(&grp_2_2_0, "k472", "Scope Gap", 0.0f, 40.0f, 5.0f, " px"));

    auto& grp_2_2_4 = g_groupboxes.emplace_back("Bullet Tracers");
    sub_2_2.add_groupbox(&grp_2_2_4, 0);
    g_cb_bt_enemy = add_cb(&grp_2_2_4, "k514", "Enemy");
    inline_cp(g_cb_bt_enemy, "k515", "Enemy Color");
    g_cb_bt_hits = add_cb(&grp_2_2_4, "k516", "Local Hits");
    inline_cp(g_cb_bt_hits, "k517", "Local Hits Color");
    g_cb_bt_misses = add_cb(&grp_2_2_4, "k518", "Local Misses");
    inline_cp(g_cb_bt_misses, "k519", "Local Misses Color");
    g_cb_bt_friendly = add_cb(&grp_2_2_4, "k520", "Friendly");
    inline_cp(g_cb_bt_friendly, "k521", "Friendly Color");
    auto any_bt = [] {
        return (g_cb_bt_enemy && g_cb_bt_enemy->checked()) ||
               (g_cb_bt_hits && g_cb_bt_hits->checked()) ||
               (g_cb_bt_misses && g_cb_bt_misses->checked()) ||
               (g_cb_bt_friendly && g_cb_bt_friendly->checked());
    };
    vis_fn(any_bt, add_cmb(&grp_2_2_4, "k524", "Type", {"Beam", "Line"}));
    auto* sl_bt_width = add_sl(&grp_2_2_4, "k522", "Width", 0.0f, 5.0f, 2.0f, " px");
    sl_bt_width->set_step(0.1f);
    vis_fn(any_bt, sl_bt_width);
    auto* sl_bt_dur = add_sl(&grp_2_2_4, "k523", "Duration", 0.0f, 10.0f, 2.0f, "s");
    sl_bt_dur->set_step(0.1f);
    vis_fn(any_bt, sl_bt_dur);

    // Col 1: Hitmarker, Crosshair
    auto& grp_2_2_1 = g_groupboxes.emplace_back("Hitmarker");
    sub_2_2.add_groupbox(&grp_2_2_1, 1);
    auto* mc_hm = add_mc(&grp_2_2_1, "k473", "Enable", {"Crosshair", "Model"});
    inline_cp(mc_hm, "k474", "Default", {220, 220, 220, 255}, false);
    inline_cp(mc_hm, "k475", "Headshot", {40, 186, 235, 255}, false);
    inline_cp(mc_hm, "k476", "Lethal", {223, 154, 164, 255}, false);
    add_cb(&grp_2_2_1, "k477", "Damage Indicator");
    auto* cb_pexp = add_cb(&grp_2_2_1, "k478", "Particle Explosion");
    inline_cp(cb_pexp, "k479", "Particle Explosion Color");
    g_cmb_hitsound = add_cmb(&grp_2_2_1, "k480", "Hitsound", {"Off", "Default", "Custom"});
    g_cmb_killsound = add_cmb(&grp_2_2_1, "k481", "Killsound", {"Off", "Default", "Custom"});
    auto any_sound = [] {
        return (g_cmb_hitsound && g_cmb_hitsound->selected_index() != 0) ||
               (g_cmb_killsound && g_cmb_killsound->selected_index() != 0);
    };
    vis_fn(any_sound, add_sl(&grp_2_2_1, "k482", "Volume", 0.0f, 100.0f, 50.0f, "%"));
    vis_fn(any_sound, add_btn(&grp_2_2_1, "Open File Location"));

    auto& grp_2_2_3 = g_groupboxes.emplace_back("Crosshair");
    sub_2_2.add_groupbox(&grp_2_2_3, 1);
    add_cb(&grp_2_2_3, "k508", "Force Crosshair");
    auto* cb_sc = add_cb(&grp_2_2_3, "k509", "Spread Crosshair");
    inline_cp(cb_sc, "k510", "Spread Crosshair Color", {220, 220, 220, 255}, false);
    auto* cb_pen = add_cb(&grp_2_2_3, "k511", "Penetration Crosshair");
    inline_cp(cb_pen, "k512", "Penetrable", {40, 186, 235, 255}, false);
    inline_cp(cb_pen, "k513", "Inpenetrable", {223, 154, 164, 255}, false);

    // Col 2: World
    auto& grp_2_2_2 = g_groupboxes.emplace_back("World");
    sub_2_2.add_groupbox(&grp_2_2_2, 2);
    auto* cb_mw = add_cb(&grp_2_2_2, "k484", "Modulate World");
    inline_cp(cb_mw, "k485", "Modulate World Color", {50, 50, 50, 255}, false);
    auto* cb_mp = add_cb(&grp_2_2_2, "k486", "Modulate Props");
    inline_cp(cb_mp, "k487", "Modulate Props Color", {193, 154, 164, 100});
    auto* cb_ms = add_cb(&grp_2_2_2, "k488", "Modulate Sun");
    inline_cp(cb_ms, "k489", "Modulate Sun Color", {193, 154, 164, 255}, false);
    auto* cb_mf = add_cb(&grp_2_2_2, "k490", "Modulate Fire");
    inline_cp(cb_mf, "k491", "Modulate Fire Color", {193, 154, 164, 255}, false);
    auto* cb_amb = add_cb(&grp_2_2_2, "k492", "Modulate Ambient Light");
    inline_cp(cb_amb, "k493", "Modulate Ambient Light Color", {193, 154, 164, 255}, false);
    vis_cb(cb_amb, add_sl(&grp_2_2_2, "k494", "Ambient Light Intensity", 0.0f, 500.0f, 100.0f, "%"));
    auto* cb_fog = add_cb(&grp_2_2_2, "k495", "Modulate Fog");
    inline_cp(cb_fog, "k496", "Modulate Fog Color", {193, 154, 164, 255}, false);
    vis_cb(cb_fog, add_sl(&grp_2_2_2, "k497", "Fog Distance", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_fog, add_sl(&grp_2_2_2, "k498", "Fog Density", 0.0f, 100.0f, 50.0f, "%"));
    auto* cb_blm = add_cb(&grp_2_2_2, "k499", "Modulate Bloom");
    vis_cb(cb_blm, add_sl(&grp_2_2_2, "k500", "Bloom Scale", 0.0f, 100.0f, 50.0f, "%"));
    add_sl(&grp_2_2_2, "k501", "Auto Exposure Scale", 0.0f, 100.0f, 50.0f, "%");
    add_cb(&grp_2_2_2, "k502", "Full Bright");
    add_cb(&grp_2_2_2, "k503", "Sunset Mode");
    auto* cmb_sky = add_cmb(
        &grp_2_2_2, "k505", "Skybox",
        {"Off",          "Tibet",       "Baggage",   "Italy",       "Aztec",     "Vertigo",
         "Daylight",     "Daylight 2",  "Clouds",    "Clouds 2",    "Gray",      "Clear",
         "Canals",       "Cobblestone", "Assault",   "Clouds Dark", "Night",     "Night 2",
         "Night Flat",   "Dusty",       "Rainy",     "Custom"});
    inline_cp(cmb_sky, "k506", "Modulate Skybox Color", {255, 255, 255, 255}, false);
    vis_cmb_eq(cmb_sky, 21, add_btn(&grp_2_2_2, "Open File Location"));
    cur_section = ConfigBinding::Section::misc;
    auto& tab_3 = g_tabs.emplace_back("Misc", "D", render::MenuIconId::misc_tab);
    g_window.add_tab(&tab_3);
    auto& sub_3_0 = g_subtabs.emplace_back("Main");
    sub_3_0.set_auto_balance(false);
    tab_3.add_subtab(&sub_3_0);

    // Col 0: Config (0x40414E02)
    auto& grp_3_0_3 = g_groupboxes.emplace_back("Config");
    sub_3_0.add_groupbox(&grp_3_0_3, 0);
    g_cfg_list_box = add_list(&grp_3_0_3, "k554", "#list", {});
    add_btn(&grp_3_0_3, "Open File Location")->set_on_click([] {
        ShellExecuteA(nullptr, "open", get_config_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        refresh_config_list();
    });
    g_cfg_name_box = add_tb(&grp_3_0_3, "Name", "Config name...");
    add_btn(&grp_3_0_3, "Create")->set_on_click([] {
        if (!g_cfg_name_box || g_cfg_name_box->text().empty()) return;
        const std::string cfg_name = sanitize_name(g_cfg_name_box->text());
        if (cfg_name.empty()) return;
        save_config_by_name(cfg_name);
        refresh_config_list();
        if (g_cfg_list_box) {
            const auto& items = g_cfg_list_box->items();
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (items[i] == cfg_name) {
                    g_cfg_list_box->set_selected_index(i);
                    break;
                }
            }
        }
    });
    auto* btn_del_cfg = add_btn(&grp_3_0_3, "Delete");
    btn_del_cfg->set_require_confirm(true);
    btn_del_cfg->set_on_click([] {
        const std::string cfg_name = active_config_name();
        if (cfg_name.empty()) return;
        const std::string p = config_path_for(cfg_name);
        DeleteFileA(p.c_str());
        refresh_config_list();
    });
    auto* btn_reset_cfg = add_btn(&grp_3_0_3, "Reset To Default");
    btn_reset_cfg->set_require_confirm(true);
    btn_reset_cfg->set_on_click([] { reset_all_to_defaults(); });
    g_mc_cfg_manage = add_mc(&grp_3_0_3, "k560", "Manage", {"Aimbot", "Antiaim", "Visuals", "Misc", "Skins", "Keybinds", "Colors", "Scripts"}, true);
    auto* btn_load_cfg = add_btn(&grp_3_0_3, "Load");
    btn_load_cfg->set_require_confirm(true);
    btn_load_cfg->set_on_click([] { load_active_config(); });
    auto* btn_save_cfg = add_btn(&grp_3_0_3, "Save");
    btn_save_cfg->set_require_confirm(true);
    btn_save_cfg->set_on_click([] {
        const std::string cfg_name = active_config_name();
        if (cfg_name.empty()) return;
        save_config_by_name(cfg_name);
        refresh_config_list();
    });

    // Col 1: Personalization, Movement (0x40410F46, 0x4041197F)
    auto& grp_3_0_0 = g_groupboxes.emplace_back("Personalization");
    sub_3_0.add_groupbox(&grp_3_0_0, 1);
    g_cp_accent_color = inline_cp(add_lbl(&grp_3_0_0, "Accent Color"), "k525", "accent color color", {193, 154, 164, 255}, false);
    g_cb_lock_layout = add_cb(&grp_3_0_0, "k526a", "Lock Menu Layout");
    g_cb_hide_watermark = add_cb(&grp_3_0_0, "k526", "Hide Watermark");
    g_kb_window_toggle = inline_kb(add_lbl(&grp_3_0_0, "Window Toggle"), "k528", "window toggle key", 72, KeybindMode::toggle, true);

    auto& grp_3_0_1 = g_groupboxes.emplace_back("Movement");
    sub_3_0.add_groupbox(&grp_3_0_1, 1);
    add_cb(&grp_3_0_1, "k529", "Bunnyhop");
    // In primordial.bin, Hop Chance / Min. Hops / Max. Hops bind to sub_403C5CB0() -> false (always hidden)
    add_sl(&grp_3_0_1, "k530", "Hop Chance", 0.0f, 100.0f, 50.0f, "%")->set_visible(false);
    add_sl(&grp_3_0_1, "k531", "Min. Hops", 0.0f, 16.0f, 2.0f, "")->set_visible(false);
    auto* sl_max_hops = add_sl(&grp_3_0_1, "k532", "Max. Hops", 0.0f, 16.0f, 2.0f, "");
    sl_max_hops->set_value_alias(16.0f, "Infinite");
    sl_max_hops->set_visible(false);
    auto* cb_straf = add_cb(&grp_3_0_1, "k533", "Autostrafer");
    vis_cb(cb_straf, add_sl(&grp_3_0_1, "k534", "Strafe Smoothing", 0.0f, 100.0f, 50.0f, "%"));
    vis_cb(cb_straf, add_cb(&grp_3_0_1, "k535", "Easy Strafe"));
    inline_kb(add_lbl(&grp_3_0_1, "Slow Walk"), "k537", "slow walk key");
    add_sl(&grp_3_0_1, "k538", "Speed", 0.0f, 100.0f, 50.0f, "%");
    add_cb(&grp_3_0_1, "k539", "Fast Stop");
    add_cb(&grp_3_0_1, "k540", "Infinite Duck Stamina");
    inline_kb(add_lbl(&grp_3_0_1, "Edge Jump"), "k542", "edge jump key");
    inline_kb(add_lbl(&grp_3_0_1, "Sneak"), "k544", "sneak key");
    inline_kb(add_lbl(&grp_3_0_1, "Edge Bug Helper"), "k546", "edge bug helper key");
    inline_kb(add_lbl(&grp_3_0_1, "Jump Bug"), "k548", "jump bug key");

    // Col 2: Info Logs, Indicators (0x40414054, 0x40416CEF)
    auto& grp_3_0_2 = g_groupboxes.emplace_back("Info Logs");
    sub_3_0.add_groupbox(&grp_3_0_2, 2);
    g_row_info_logs = add_row(&grp_3_0_2, "k549", "button_row", {"Screen", "Console"});
    g_cb_log_damage = add_cb(&grp_3_0_2, "k550", "Damage");
    g_cb_log_hurt = add_cb(&grp_3_0_2, "k551", "Hurt");
    g_cb_log_purchase = add_cb(&grp_3_0_2, "k552", "Purchase");
    g_cb_log_aimbot = add_cb(&grp_3_0_2, "k553", "Aimbot");

    auto& grp_3_0_4 = g_groupboxes.emplace_back("Indicators");
    sub_3_0.add_groupbox(&grp_3_0_4, 2);
    g_row_ind_type = add_row(&grp_3_0_4, "k563", "button_row", {"Spectators", "Keybinds", "Exploits"});
    g_cb_ind_enable = add_cb(&grp_3_0_4, "k564", "Enable");
    g_sl_ind_alpha = add_sl(&grp_3_0_4, "k565", "Transparency", 0.0f, 100.0f, 50.0f, "%");
    vis_cb(g_cb_ind_enable, g_sl_ind_alpha);
    g_cb_ind_no_header = add_cb(&grp_3_0_4, "k566", "Disable Header");
    vis_cb(g_cb_ind_enable, g_cb_ind_no_header);
    add_cb(&grp_3_0_4, "k567", "Show All");
    g_cb_ind_spec_all = &g_checkboxes.back();
    g_ind_spec_elems.push_back(&g_checkboxes.back());
    add_cb(&grp_3_0_4, "k568", "Show Mode");
    g_cb_ind_show_mode = &g_checkboxes.back();
    g_ind_spec_elems.push_back(&g_checkboxes.back());
    g_ind_kb_rage = add_mc(&grp_3_0_4, "k569", "Keybinds", {"Resolver Override", "Body Lean Resolver", "Hideshots", "Doubletap", "Fake Ping", "Dormant Aimbot", "Autopeek", "Slow Walk", "Fakeduck", "Desync Invert", "Body Lean Invert", "Auto Direction", "Force Lethal", "Force Safepoint", "Min. Damage Override", "Hitchance Override", "Hitbox Override", "Force Body Lean Safepoint", "Fire Extinguisher", "Edgejump", "Sneak", "Edgebug Helper", "Jumpbug", "Nade Helper", "Nade Helper (Auto Throw)"});
    g_ind_kb_legit = add_mc(&grp_3_0_4, "k570", "Keybinds", {"Aimbot", "Triggerbot", "Slow Walk", "Fire Extinguisher", "Edgejump", "Sneak", "Edgebug Helper", "Jumpbug", "Nade Helper", "Nade Helper (Auto Throw)"});
    add_cb(&grp_3_0_4, "k571", "Show All");
    g_cb_ind_kb_all = &g_checkboxes.back();
    g_ind_kb_elems.push_back(&g_checkboxes.back());
    add_cb(&grp_3_0_4, "k572", "Show Mode");
    g_cb_ind_kb_mode = &g_checkboxes.back();
    g_ind_kb_elems.push_back(&g_checkboxes.back());
    add_cb(&grp_3_0_4, "k573", "Show Always-On Keybinds");
    g_cb_ind_always_on = &g_checkboxes.back();
    g_ind_kb_elems.push_back(&g_checkboxes.back());
    add_cb(&grp_3_0_4, "k574", "Show Key");
    g_cb_ind_kb_key = &g_checkboxes.back();
    g_ind_kb_elems.push_back(&g_checkboxes.back());
    g_mc_ind_exploits = add_mc(&grp_3_0_4, "k575", "Exploits", {"Tickbase Charge", "Desync", "Fakelag", "Break Lag Compensation", "Body Lean", "Head Height"});
    g_ind_exp_elems.push_back(&g_multicombos.back());

    auto& sub_3_1 = g_subtabs.emplace_back("Utility");
    sub_3_1.set_auto_balance(false);
    tab_3.add_subtab(&sub_3_1);

    // Col 0: General
    auto& grp_3_1_0 = g_groupboxes.emplace_back("General");
    sub_3_1.add_groupbox(&grp_3_1_0, 0);
    add_cb(&grp_3_1_0, "k576", "Clantag");
    add_cb(&grp_3_1_0, "k577", "Fast nade");
    add_cb(&grp_3_1_0, "k578", "Unlock Inventory");
    add_cb(&grp_3_1_0, "k581", "Show Hidden Cvars");
    add_cb(&grp_3_1_0, "k582", "Auto Pistol");
    add_cb(&grp_3_1_0, "k583", "Filter Console");
    add_cb(&grp_3_1_0, "k586", "Super Toss");
    inline_kb(add_lbl(&grp_3_1_0, "Fire Extinguisher"), "k585", "Fire Extinguisher Key");

    // Col 1: Buybot
    auto& grp_3_1_1 = g_groupboxes.emplace_back("Buybot");
    sub_3_1.add_groupbox(&grp_3_1_1, 1);
    g_cb_buy_enable = add_cb(&grp_3_1_1, "k590", "Enable");
    vis_cb(g_cb_buy_enable, add_cb(&grp_3_1_1, "k591", "Disable In Pistol Round"));
    vis_cb(g_cb_buy_enable, add_cmb(&grp_3_1_1, "k592", "Primary", {"Off", "Auto", "Scout", "AWP"}));
    vis_cb(g_cb_buy_enable, add_cmb(&grp_3_1_1, "k593", "Fallback Primary", {"None", "Auto", "Scout", "Awp"}));
    vis_cb(g_cb_buy_enable, add_cmb(&grp_3_1_1, "k594", "Secondary", {"Off", "Duals", "P250", "Alt Pistol", "Heavy"}));
    vis_cb(g_cb_buy_enable, add_cb(&grp_3_1_1, "k595", "Only if weapon slot empty"));
    vis_cb(g_cb_buy_enable, add_mc(&grp_3_1_1, "k596", "Grenades", {"High Explosive", "Fire", "Smoke", "Flash"}));
    vis_cb(g_cb_buy_enable, add_mc(&grp_3_1_1, "k597", "Equipment", {"Armor", "Helmet", "Defuser", "Zeus"}));

    // Col 2: Auto Nade Release
    auto& grp_3_1_3 = g_groupboxes.emplace_back("Auto Nade Release");
    sub_3_1.add_groupbox(&grp_3_1_3, 2);
    add_cb(&grp_3_1_3, "k600", "Auto Fire Release");
    add_cb(&grp_3_1_3, "k601", "Auto Smoke Release");
    vis_cb(add_cb(&grp_3_1_3, "k602", "Auto HE Release"), add_sl(&grp_3_1_3, "k603", "HE Damage", 0.0f, 100.0f, 50.0f, " hp"));

    auto& sub_3_2 = g_subtabs.emplace_back("Nade Helper");
    sub_3_2.set_auto_balance(false);
    tab_3.add_subtab(&sub_3_2);

    // Col 0: General
    auto& grp_3_2_0 = g_groupboxes.emplace_back("General");
    sub_3_2.add_groupbox(&grp_3_2_0, 0);
    inline_kb(add_lbl(&grp_3_2_0, "Enable"), "k605", "Enable Key");
    inline_kb(add_lbl(&grp_3_2_0, "Autothrow"), "k607", "Autothrow Key", 0, KeybindMode::off, false, true);
    add_sl(&grp_3_2_0, "k607v", "Visibility Threshold", 0.0f, 1500.0f, 1000.0f, "");
    auto* lbl_nh_col = add_lbl(&grp_3_2_0, "Colors");
    inline_cp(lbl_nh_col, "k609", "Background", {28, 28, 28, 255});
    inline_cp(lbl_nh_col, "k610", "Text", {200, 200, 200, 255});
    inline_cp(lbl_nh_col, "k611", "Description Text", {120, 120, 120, 255});
    auto* tb_nh_filter = add_tb(&grp_3_2_0, "Filter", "Search...");
    register_filter_pair(tb_nh_filter, add_list(&grp_3_2_0, "k613", "List", {"List"}));
    add_btn(&grp_3_2_0, "Add Nade");
    add_btn(&grp_3_2_0, "Save Nades");

    // Col 1: Grenade Details
    auto& grp_3_2_1 = g_groupboxes.emplace_back("Grenade Details");
    sub_3_2.add_groupbox(&grp_3_2_1, 1);
    add_btn(&grp_3_2_1, "Delete Nade");
    add_tb(&grp_3_2_1, "From", "Search...");
    add_tb(&grp_3_2_1, "To", "Search...");
    add_tb(&grp_3_2_1, "Description", "Search...");
    add_btn(&grp_3_2_1, "Teleport To Location");
    inline_kb(add_lbl(&grp_3_2_1, "Teleport Key"), "k622", "Key", 0, KeybindMode::toggle, true, true);
    add_btn(&grp_3_2_1, "Undo Changes");

    // Col 2: Grenade Properties
    auto& grp_3_2_2 = g_groupboxes.emplace_back("Grenade Properties");
    sub_3_2.add_groupbox(&grp_3_2_2, 2);
    add_mc(&grp_3_2_2, "k624", "Available Grenades", {"Explosive", "Smoke", "Fire", "Flash"});
    add_btn(&grp_3_2_2, "Set Location");
    add_cb(&grp_3_2_2, "k626", "Duck");
    add_cmb(&grp_3_2_2, "k627", "Throw Strength", {"Left Click", "Left + Right Click", "Right Click"});
    add_cb(&grp_3_2_2, "k628", "Jump");
    auto* sl_delay_ticks = add_sl(&grp_3_2_2, "k629", "Throw Delay Ticks", 0.0f, 64.0f, 0.0f, " ticks");
    sl_delay_ticks->set_value_alias(0.0f, "None");
    auto* sl_run_ticks = add_sl(&grp_3_2_2, "k630", "Run Ticks", 0.0f, 128.0f, 0.0f, " ticks");
    sl_run_ticks->set_value_alias(0.0f, "None");
    auto* sl_dir = add_sl(&grp_3_2_2, "k631", "Direction", -180.0f, 180.0f, 0.0f, " deg");
    sl_dir->set_value_alias(0.0f, "Forward");
    sl_dir->set_value_alias(-180.0f, "Backwards");
    sl_dir->set_value_alias(180.0f, "Backwards");
    sl_dir->set_value_alias(-90.0f, "Left");
    sl_dir->set_value_alias(90.0f, "Right");
    add_cb(&grp_3_2_2, "k632", "Hold Shift");
    auto* cb_rec = add_cb(&grp_3_2_2, "k633", "Recovery");
    auto* sl_rec_dir = add_sl(&grp_3_2_2, "k634", "Direction", -180.0f, 180.0f, 0.0f, " deg");
    sl_rec_dir->set_value_alias(0.0f, "Forward");
    sl_rec_dir->set_value_alias(-180.0f, "Backwards");
    sl_rec_dir->set_value_alias(180.0f, "Backwards");
    sl_rec_dir->set_value_alias(-90.0f, "Left");
    sl_rec_dir->set_value_alias(90.0f, "Right");
    vis_cb(cb_rec, sl_rec_dir);
    vis_cb(cb_rec, add_cb(&grp_3_2_2, "k635", "Recovery Jump"));

    cur_section = ConfigBinding::Section::skins;
    auto& tab_4 = g_tabs.emplace_back("Skins", "E", render::MenuIconId::skins_tab);
    g_window.add_tab(&tab_4);
    auto& sub_4_0 = g_subtabs.emplace_back("Viewmodel");
    sub_4_0.set_auto_balance(false);
    tab_4.add_subtab(&sub_4_0);

    // Col 0: General
    auto& grp_4_0_0 = g_groupboxes.emplace_back("General");
    sub_4_0.add_groupbox(&grp_4_0_0, 0);
    add_cb(&grp_4_0_0, "k636", "Enable");
    auto* tb_wpn_filter = add_tb(&grp_4_0_0, "Filter", "Search...");
    auto* lb_wpn = add_list(&grp_4_0_0, "k638", "Current Weapon", {
        "CT Knife", "T Knife", "CT Gloves", "T Gloves", "Desert Eagle", "Dual Berettas",
        "Five-SeveN", "Glock-18", "AK-47", "AUG", "AWP", "Famas", "G3SG1", "Galil AR",
        "M249", "M4A4", "MAC-10", "P90", "MP5-SD", "UMP-45", "XM1014", "PP-Bizon",
        "MAG-7", "Negev", "Sawed-Off", "Tec-9", "P2000", "MP7", "MP9", "Nova",
        "P250", "SCAR-20", "SG 553", "SSG 08", "M4A1-S", "USP-S", "CZ75-Auto", "R8 Revolver"
    });
    register_filter_pair(tb_wpn_filter, lb_wpn);

    // Col 1: Weapon Modification
    auto& grp_4_0_1 = g_groupboxes.emplace_back("Weapon Modification");
    sub_4_0.add_groupbox(&grp_4_0_1, 1);
    add_cb(&grp_4_0_1, "k639", "Apply Skin");
    add_cmb(&grp_4_0_1, "k640", "Override Knife", {"Off", "Default", "Custom"});
    add_cmb(&grp_4_0_1, "k641", "Override Glove", {"Off", "Default", "Custom"});
    add_cb(&grp_4_0_1, "k642", "Filter Skins By Weapon", true);
    auto* tb_skin_filter = add_tb(&grp_4_0_1, "Filter", "Search...");
    register_filter_pair(tb_skin_filter, add_list(&grp_4_0_1, "k644", "Skins", {"Skins"}));
    add_sl(&grp_4_0_1, "k645", "Skin ID", 0.0f, 20000.0f, 0.0f, "");

    // Col 2: Preview, Skin Modification (0x4042B2D8, 0x4042B5B2)
    auto& grp_4_0_2 = g_groupboxes.emplace_back("Preview");
    sub_4_0.add_groupbox(&grp_4_0_2, 2);

    auto& grp_4_0_3 = g_groupboxes.emplace_back("Skin Modification");
    sub_4_0.add_groupbox(&grp_4_0_3, 2);
    add_sl(&grp_4_0_3, "k646", "Wear", 0.0f, 100.0f, 0.0f, "%");
    add_sl(&grp_4_0_3, "k647", "Seed", 0.0f, 1000.0f, 0.0f, "");
    auto* sl_skin_pearl = add_sl(&grp_4_0_3, "k648", "Pearlescence", 0.0f, 100.0f, 0.0f, "%");
    sl_skin_pearl->set_value_alias(0.0f, "Off");
    auto* cb_sk_col = add_cb(&grp_4_0_3, "k649", "Colors");
    g_skin_custom_colors[0] = inline_cp(cb_sk_col, "k650", "#1", {255, 255, 255, 255}, false);
    g_skin_custom_colors[1] = inline_cp(cb_sk_col, "k651", "#2", {255, 255, 255, 255}, false);
    g_skin_custom_colors[2] = inline_cp(cb_sk_col, "k652", "#3", {255, 255, 255, 255}, false);
    g_skin_custom_colors[3] = inline_cp(cb_sk_col, "k653", "#4", {255, 255, 255, 255}, false);
    vis_cb(cb_sk_col, g_skin_custom_colors[0]);
    vis_cb(cb_sk_col, g_skin_custom_colors[1]);
    vis_cb(cb_sk_col, g_skin_custom_colors[2]);
    vis_cb(cb_sk_col, g_skin_custom_colors[3]);
    auto* btn_reset_skin_cols = add_btn(&grp_4_0_3, "Reset Custom Colors");
    btn_reset_skin_cols->set_on_click([] {
        for (ColorPicker* cp : g_skin_custom_colors) {
            if (cp) cp->set_color({255, 255, 255, 255});
        }
    });
    vis_cb(cb_sk_col, btn_reset_skin_cols);

    auto& sub_4_1 = g_subtabs.emplace_back("Cosmetics");
    sub_4_1.set_auto_balance(false);
    tab_4.add_subtab(&sub_4_1);

    // Col 0: Player Models
    auto& grp_4_1_0 = g_groupboxes.emplace_back("Player Models");
    sub_4_1.add_groupbox(&grp_4_1_0, 0);
    add_row(&grp_4_1_0, "k655", "button_row", {"T Model", "CT Model"});
    add_cb(&grp_4_1_0, "k656", "Enable");
    add_cb(&grp_4_1_0, "k657", "Filter By Team");
    auto* tb_mdl_filter = add_tb(&grp_4_1_0, "Filter", "Search...");
    auto* lb_mdl = add_list(&grp_4_1_0, "k659", "Current Model", {"Default", "Special Agent Ava | FBI", "Cmdr. Mae 'Dead Cold' Jamison | SWAT", "Sir Bloody Miami Darryl | The Professionals", "Number K | The Professionals", "Safecracker Voltzmann | The Professionals", "Getaway Sally | The Professionals", "The Elite Mr. Muhlik | Elite Crew"});
    register_filter_pair(tb_mdl_filter, lb_mdl);

    // Col 1: T Preview, CT Preview (0x4042E6E5, 0x4042E9BF)
    auto& grp_4_1_1 = g_groupboxes.emplace_back("T Preview");
    sub_4_1.add_groupbox(&grp_4_1_1, 1);
    auto& grp_4_1_2 = g_groupboxes.emplace_back("CT Preview");
    sub_4_1.add_groupbox(&grp_4_1_2, 1);

    // Col 2: Masks (0x4042EC99)
    auto& grp_4_1_3 = g_groupboxes.emplace_back("Masks");
    sub_4_1.add_groupbox(&grp_4_1_3, 2);
    add_row(&grp_4_1_3, "k660", "button_row", {"T Mask", "CT Mask"});
    add_cb(&grp_4_1_3, "k661", "Enable");
    auto* tb_mask_filter = add_tb(&grp_4_1_3, "Filter", "Search...");
    auto* lb_mask = add_list(&grp_4_1_3, "k663", "Current Mask", {"None", "Anaglyph", "Boar", "Bunny", "Chains", "Clown", "Dallas", "Doll", "Monkey", "Pumpkin", "Skull", "Wolf"});
    register_filter_pair(tb_mask_filter, lb_mask);

    cur_section = ConfigBinding::Section::scripts;
    auto& tab_5 = g_tabs.emplace_back("Scripts", "F", render::MenuIconId::scripts_tab);
    tab_5.set_always_show_sidebar(true);
    g_tab_scripts = &tab_5;
    g_window.add_tab(&tab_5);
    auto& sub_5_0 = g_subtabs.emplace_back("Main");
    sub_5_0.set_auto_balance(false);
    tab_5.add_subtab(&sub_5_0);
    auto& grp_5_0_0 = g_groupboxes.emplace_back("General");
    sub_5_0.add_groupbox(&grp_5_0_0, 0);
    auto* tb_lua_filter = add_tb(&grp_5_0_0, "Filter", "Enter Text");
    g_lua_list_box = add_list(&grp_5_0_0, "k665", "Available scripts", {"none"}, 12);
    register_filter_pair(tb_lua_filter, g_lua_list_box);
    add_btn(&grp_5_0_0, "Open File Location")->set_on_click([] {
        ShellExecuteA(nullptr, "open", get_scripts_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        refresh_scripts_list();
    });
    add_btn(&grp_5_0_0, "Refresh Cloud Scripts")->set_on_click([] { refresh_scripts_list(); });
    add_btn(&grp_5_0_0, "Run Script")->set_on_click([] {
        if (!g_lua_list_box || !g_tab_scripts) return;
        const auto& items = g_lua_list_box->items();
        const std::size_t idx = g_lua_list_box->selected_index();
        if (idx >= items.size()) return;
        const std::string fname = items[idx];
        if (fname.empty() || fname == "none") return;
        for (const auto& entry : g_loaded_scripts) {
            if (entry.filename == fname) return;
        }
        std::string disp = fname;
        if (disp.size() > 4 && disp.compare(disp.size() - 4, 4, ".lua") == 0) {
            disp.erase(disp.size() - 4);
        }
        auto& s_sub = g_subtabs.emplace_back(disp);
        s_sub.set_auto_balance(false);
        auto& s_grp = g_groupboxes.emplace_back(disp);
        s_sub.add_groupbox(&s_grp, 0);
        auto& s_lbl = g_labels.emplace_back("Script: " + fname);
        s_grp.add_element(&s_lbl);
        auto& s_btn = g_buttons.emplace_back("Unload Script");
        MenuSubtab* sub_ptr = &s_sub;
        s_btn.set_on_click([fname, sub_ptr] {
            if (g_tab_scripts) g_tab_scripts->remove_subtab(sub_ptr);
            g_loaded_scripts.erase(
                std::remove_if(g_loaded_scripts.begin(), g_loaded_scripts.end(),
                               [&](const LoadedScriptEntry& e) { return e.filename == fname; }),
                g_loaded_scripts.end());
        });
        s_grp.add_element(&s_btn);
        g_tab_scripts->add_subtab(&s_sub);
        g_loaded_scripts.push_back(LoadedScriptEntry{fname, std::move(disp), &s_sub});
    });
    auto& grp_5_0_1 = g_groupboxes.emplace_back("Loaded Scripts");
    sub_5_0.add_groupbox(&grp_5_0_1, 1);
    add_btn(&grp_5_0_1, "Reload All Scripts")->set_on_click([] { refresh_scripts_list(); });
    auto* btn_unload_scripts = add_btn(&grp_5_0_1, "Unload All Scripts");
    btn_unload_scripts->set_on_click([] {
        if (g_tab_scripts) {
            for (const auto& entry : g_loaded_scripts) {
                g_tab_scripts->remove_subtab(entry.subtab);
            }
        }
        g_loaded_scripts.clear();
    });
    g_window.set_header_search(&g_tb_header_search);
    capture_default_values();
    capture_default_layout();
    g_cfg_index.reserve(g_cfg_bindings.size());
    for (std::size_t i = 0; i < g_cfg_bindings.size(); ++i) {
        g_cfg_index.emplace(g_cfg_bindings[i].key, i);
    }
    refresh_config_list();
    refresh_scripts_list();
}

void update_hud_drag(HudDragBox& box, Point2i default_pos, Point2i size) noexcept {
    if (!box.initialized) {
        box.pos = default_pos;
        box.initialized = true;
    }
    constexpr std::int32_t kButtonMouseLeft = 107;
    if (g_window.is_open() && !(g_cb_lock_layout && g_cb_lock_layout->checked()) &&
        !g_input.active_popup() && !g_input.layout_drag_mode()) {
        if (!box.dragging && g_input.is_mouse_in_rect(box.pos, size) &&
            g_input.is_key_pressed(kButtonMouseLeft)) {
            box.dragging = true;
            box.drag_offset = {g_input.mouse_pos().x - box.pos.x,
                               g_input.mouse_pos().y - box.pos.y};
        }
        if (box.dragging) {
            if (g_input.is_key_down(kButtonMouseLeft)) {
                box.pos.x = std::clamp(g_input.mouse_pos().x - box.drag_offset.x, 0,
                                       (std::max)(0, g_screen_w - size.x));
                box.pos.y = std::clamp(g_input.mouse_pos().y - box.drag_offset.y, 0,
                                       (std::max)(0, g_screen_h - size.y));
            } else {
                box.dragging = false;
                g_input.mark_layout_dirty();
            }
        }
    } else if (!g_input.is_key_down(107)) {
        if (box.dragging) {
            box.dragging = false;
            g_input.mark_layout_dirty();
        }
    }
}

void draw_hud_frame(const render::DrawListWrapper& dl, Point2i pos, std::int32_t panel_w,
                    std::int32_t header_h, std::int32_t body_h, bool show_header,
                    std::string_view title, std::uint8_t bg_alpha,
                    render::Color4u8 accent) noexcept {
    const std::int32_t total_h = header_h + body_h;
    dl.add_filled_rounded_rect({pos.x - 1, pos.y - 1}, {panel_w + 2, total_h + 2},
                               render::Color4u8{0, 0, 0, bg_alpha}, 2.0f);
    if (show_header) {
        dl.add_filled_top_rounded_rect(pos, {panel_w, header_h + 2},
                                       render::Color4u8{45, 45, 45, bg_alpha}, 2.0f);
        dl.add_filled_bottom_rounded_rect({pos.x, pos.y + header_h}, {panel_w, body_h},
                                          render::Color4u8{36, 36, 36, bg_alpha}, 2.0f);
        dl.add_text_bold({pos.x + panel_w / 2, pos.y + header_h / 2},
                         render::Color4u8::from_abgr(0xFFC8C8C8u), title, render::TextAlign::center,
                         render::text_dropshadow);
        dl.add_filled_rect({pos.x, pos.y + header_h - 1}, {panel_w, 1}, accent);
    } else {
        dl.add_filled_rounded_rect(pos, {panel_w, body_h},
                                   render::Color4u8{36, 36, 36, bg_alpha}, 2.0f);
    }
}

const char* watermark_username() noexcept {
    static char buf[128]{};
    static bool initialized = false;
    if (!initialized) {
        DWORD len = static_cast<DWORD>(sizeof(buf));
        if (!GetUserNameA(buf, &len) || buf[0] == '\0') {
            std::snprintf(buf, sizeof(buf), "user");
        }
        initialized = true;
    }
    return buf;
}

void draw_hud_overlays(render::DrawListWrapper& dl) noexcept {
    const auto accent = accent_color();
    const std::int32_t small_h = (std::max)(12, dl.calc_text_size_small("Ay").y);
    const std::int32_t bold_h = (std::max)(14, dl.calc_text_size_bold("keybinds").y);
    const std::int32_t hud_header_h = bold_h + 4;
    const std::int32_t hud_row_h = static_cast<std::int32_t>(static_cast<float>(small_h) * 1.25f);

    std::int32_t wm_h = 0;
    if (!g_cb_hide_watermark || !g_cb_hide_watermark->checked()) {
        char wm_buf[160]{};
        std::snprintf(wm_buf, sizeof(wm_buf), "primordial - %s", watermark_username());
        const Point2i txt_sz = dl.calc_text_size_small(wm_buf);
        const std::int32_t w = txt_sz.x + 8;
        const std::int32_t h = txt_sz.y + 4;
        wm_h = h;

        // Exact layout & colors from sub_40195070 (0x401958D8..0x40195993):
        // Fixed at top-left {0, 0}, sharp 0xAA2D2D2D background, 1px left accent bar, 0xFFDCDCDC text at {4, 2}.
        dl.add_filled_rect({0, 0}, {w, h}, render::Color4u8::from_abgr(0xAA2D2D2Du));
        dl.add_filled_rect({0, 0}, {1, h}, accent);
        dl.add_text_small({4, 2}, render::Color4u8::from_abgr(0xFFDCDCDCu), wm_buf,
                          render::TextAlign::left, render::text_dropshadow);
    }

    // Screen Info Logs (1:1 primordial.bin sub_4019571E):
    // Stacked directly beneath watermark, max 16 entries, 6.0s lifetime, 0.75s easeOutQuint slide + sin(t*pi/2) fade.
    {
        constexpr double kLifetimeSec = 6.0;
        constexpr double kFadeSec = 0.75;
        constexpr double kHalfPi = 1.5707963;
        const std::uint64_t now_ms = GetTickCount64();
        const double now_sec = static_cast<double>(now_ms) * 0.001;

        std::scoped_lock lock(g_info_log_mtx);
        while (!g_screen_logs.empty()) {
            const double spawn_sec = static_cast<double>(g_screen_logs.front().spawn_ms) * 0.001;
            if (g_screen_logs.size() > 16 || now_sec >= spawn_sec + kLifetimeSec) {
                g_screen_logs.pop_front();
            } else {
                break;
            }
        }

        if (!g_screen_logs.empty()) {
            const std::int32_t line_h = small_h + 4;
            const auto text_col = render::Color4u8::from_abgr(0xFFDCDCDCu);
            const auto bg_col = render::Color4u8::from_abgr(0x962D2D2Du);
            const float prev_alpha = dl.alpha();

            std::int32_t y = wm_h;
            for (const auto& entry : g_screen_logs) {
                std::int32_t total_w = 5;
                for (const auto& seg : entry.segments) {
                    if (!seg.text.empty()) {
                        total_w += dl.calc_text_size_small(seg.text).x;
                    }
                }

                const double spawn_sec = static_cast<double>(entry.spawn_ms) * 0.001;
                const double expire_sec = spawn_sec + kLifetimeSec;
                double t = 1.0;
                if (now_sec >= expire_sec - kFadeSec) {
                    t = (expire_sec - now_sec) / kFadeSec;
                } else if (now_sec <= spawn_sec + kFadeSec) {
                    t = (now_sec - spawn_sec) / kFadeSec;
                }
                t = std::clamp(t, 0.0, 1.0);

                const double u = t - 1.0;
                const double ease_out_quint = (u * u * u * u * u) + 1.0;
                const std::int32_t bg_x = -static_cast<std::int32_t>(
                    (1.0 - ease_out_quint) * static_cast<double>(total_w));
                const double fade_sin = std::sin(t * kHalfPi);
                const std::uint8_t bar_a =
                    static_cast<std::uint8_t>(std::clamp(fade_sin * 255.0, 0.0, 255.0));

                dl.add_filled_rect({bg_x, y}, {total_w, line_h}, bg_col);
                dl.add_filled_rect({0, y}, {1, line_h},
                                   render::Color4u8{accent.r, accent.g, accent.b, bar_a});

                dl.set_alpha(prev_alpha * static_cast<float>(fade_sin));
                std::int32_t x = 3;
                for (const auto& seg : entry.segments) {
                    if (seg.text.empty()) continue;
                    dl.add_text_small({x, y + 2}, seg.accent ? accent : text_col, seg.text,
                                      render::TextAlign::left, render::text_dropshadow);
                    x += dl.calc_text_size_small(seg.text).x;
                }
                dl.set_alpha(prev_alpha);
                y += line_h;
            }
        }
    }

    // 0: Spectators HUD (sub_40191DA0)
    if (g_ind_panels[0].enabled) {
        const auto& spec_cfg = g_ind_panels[0];
        if (!g_spectators.empty() || g_window.is_open()) {
            const std::uint8_t bg_alpha = static_cast<std::uint8_t>(
                std::clamp((1.0f - spec_cfg.transparency * 0.01f) * 255.0f, 25.0f, 255.0f));
            const bool show_header = !spec_cfg.disable_header;
            const std::int32_t header_h = show_header ? hud_header_h : 0;
            const std::int32_t row_h = hud_row_h;
            std::int32_t panel_w = 150;
            for (const auto& name : g_spectators) {
                panel_w = (std::max)(panel_w, dl.calc_text_size_small(name).x + 16);
            }
            const std::int32_t body_h =
                static_cast<std::int32_t>(std::max<std::size_t>(1, g_spectators.size())) * row_h + 12;
            update_hud_drag(g_ind_panels[0].drag, {16, (std::max)(48, g_screen_h / 2 - 140)},
                            {panel_w, header_h + body_h});
            const Point2i pos = g_ind_panels[0].drag.pos;

            char title_buf[48]{};
            if (g_spectators.empty()) {
                std::snprintf(title_buf, sizeof(title_buf), "spectators");
            } else {
                std::snprintf(title_buf, sizeof(title_buf), "spectators (%zu)",
                              g_spectators.size());
            }
            draw_hud_frame(dl, pos, panel_w, header_h, body_h, show_header, title_buf, bg_alpha,
                           accent);
            std::int32_t y = pos.y + header_h + 6;
            if (g_spectators.empty()) {
                dl.add_text_small({pos.x + 6, y + row_h / 2},
                                  render::Color4u8::from_abgr(0xFF7F7F7Fu), "none",
                                  render::TextAlign::center_y, render::text_dropshadow);
            } else {
                for (const auto& name : g_spectators) {
                    dl.add_text_small({pos.x + 6, y + row_h / 2},
                                      render::Color4u8::from_abgr(0xFFC8C8C8u), name,
                                      render::TextAlign::center_y, render::text_dropshadow);
                    y += row_h;
                }
            }
        }
    }

    // 1: Keybinds HUD (sub_4018FDB0)
    if (g_ind_panels[1].enabled) {
        const auto& kb_cfg = g_ind_panels[1];
        const bool show_all = g_cb_ind_kb_all && g_cb_ind_kb_all->checked();
        const bool show_mode = !g_cb_ind_kb_mode || g_cb_ind_kb_mode->checked();
        const bool show_always = g_cb_ind_always_on && g_cb_ind_always_on->checked();
        const bool show_key = g_cb_ind_kb_key && g_cb_ind_kb_key->checked();
        const bool is_legit = g_window.is_legit_mode();
        const MultiCombo* filter_mc = is_legit ? g_ind_kb_legit : g_ind_kb_rage;

        // Resolve currently held weapon group (mirrors sub_401C2860), defaulting to "auto"/"rifles".
        std::int16_t held_wpn_id = -1;
        const auto& eng = engine::get_engine();
        const auto& nv = engine::get_netvars();
        if (eng.is_in_game()) {
            const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
            if (local.valid()) {
                const sdk::WeaponEntity wpn(
                    eng.get_client_entity_from_handle(local.active_weapon_handle(nv)));
                if (wpn.valid()) {
                    held_wpn_id = wpn.item_definition_index(nv);
                }
            }
        }
        auto rage_wpn_prefix = [](std::int16_t id) noexcept -> const char* {
            switch (id) {
            case 31: return "zeus";
            case 9: return "awp";
            case 40: return "scout";
            case 1: return "deagle";
            case 64: return "r8";
            case 2:
            case 3:
            case 4:
            case 30:
            case 32:
            case 36:
            case 61:
            case 63: return "rpistol";
            case 11:
            case 38: return "auto";
            default: return (id > 0) ? "rother" : "auto";
            }
        };
        auto legit_wpn_prefix = [](std::int16_t id) noexcept -> const char* {
            switch (id) {
            case 1:
            case 2:
            case 3:
            case 4:
            case 30:
            case 32:
            case 36:
            case 61:
            case 63:
            case 64: return "pistols";
            case 17:
            case 19:
            case 23:
            case 24:
            case 26:
            case 33:
            case 34: return "smgs";
            case 25:
            case 27:
            case 29:
            case 35: return "shotguns";
            case 9:
            case 11:
            case 38:
            case 40: return "snipers";
            case 14:
            case 28: return "lmgs";
            default: return "rifles";
            }
        };

        auto find_kb = [](std::string_view cfg_key) -> const Keybind* {
            const auto* b = find_cfg(cfg_key);
            if (b && b->kind == ConfigBinding::Kind::kb) {
                return static_cast<const Keybind*>(b->ptr);
            }
            return nullptr;
        };

        struct HudBindEntry {
            const char* hud_label;
            const Keybind* kb;
        };
        std::vector<HudBindEntry> entries;
        entries.reserve(25);
        if (!is_legit) {
            const std::string rpfx = rage_wpn_prefix(held_wpn_id);
            entries.push_back({"resolver override", find_kb("k10")});
            entries.push_back({"body lean resolver", find_kb("k8")});
            entries.push_back({"hideshots", find_kb("k35")});
            entries.push_back({"doubletap", find_kb("k28")});
            entries.push_back({"fake ping", find_kb("k40")});
            entries.push_back({"dormant aimbot", find_kb("k18")});
            entries.push_back({"autopeek", find_kb("k12")});
            entries.push_back({"slow walk", find_kb("k537")});
            entries.push_back({"fakeduck", find_kb("k270")});
            entries.push_back({"desync invert", find_kb("k283")});
            entries.push_back({"body lean invert", find_kb("k285")});
            entries.push_back({"auto direction", find_kb("k322")});
            entries.push_back({"force lethal", find_kb(rpfx + "_lsk")});
            entries.push_back({"force safepoint", find_kb(rpfx + "_ospk")});
            entries.push_back({"min. damage override", find_kb(rpfx + "_odmgk")});
            entries.push_back({"hitchance override", find_kb(rpfx + "_ohck")});
            entries.push_back({"hitbox override", find_kb(rpfx + "_ohbk")});
            entries.push_back({"force body lean safepoint", find_kb(rpfx + "_oblk")});
            entries.push_back({"fire extinguisher", find_kb("k585")});
            entries.push_back({"edge jump", find_kb("k542")});
            entries.push_back({"sneak", find_kb("k544")});
            entries.push_back({"edge bug helper", find_kb("k546")});
            entries.push_back({"jump bug", find_kb("k548")});
            entries.push_back({"nade helper", find_kb("k605")});
            entries.push_back({"nade helper (auto throw)", find_kb("k607")});
        } else {
            const std::string lpfx = std::string("leg_") + legit_wpn_prefix(held_wpn_id);
            entries.push_back({"aimbot", find_kb(lpfx + "_ak")});
            entries.push_back({"triggerbot", find_kb(lpfx + "_tk")});
            entries.push_back({"slow walk", find_kb("k537")});
            entries.push_back({"fire extinguisher", find_kb("k585")});
            entries.push_back({"edge jump", find_kb("k542")});
            entries.push_back({"sneak", find_kb("k544")});
            entries.push_back({"edge bug helper", find_kb("k546")});
            entries.push_back({"jump bug", find_kb("k548")});
            entries.push_back({"nade helper", find_kb("k605")});
            entries.push_back({"nade helper (auto throw)", find_kb("k607")});
        }

        struct ActiveBind {
            const char* name;
            std::string tag;
            render::Color4u8 color;
        };
        std::vector<ActiveBind> active;
        for (std::size_t idx = 0; idx < entries.size(); ++idx) {
            const Keybind* kb = entries[idx].kb;
            if (!kb) continue;
            if (filter_mc && !filter_mc->is_selected(idx)) continue;
            const KeybindMode m = kb->mode();
            if (m == KeybindMode::off) continue;
            if (m == KeybindMode::always_on && !show_always) continue;
            const bool is_on = kb->is_active(g_input);
            if (!show_all && !is_on) continue;

            std::string tag;
            if (show_mode) {
                switch (m) {
                case KeybindMode::toggle: tag = "(toggled)"; break;
                case KeybindMode::hold_on: tag = "(hold on)"; break;
                case KeybindMode::hold_off: tag = "(hold off)"; break;
                default: break;
                }
            }
            if (show_key && m != KeybindMode::always_on && kb->key() != 0) {
                std::string kname(kb->key_name());
                for (char& ch : kname) {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                if (!tag.empty() && tag.back() == ')') {
                    tag.pop_back();
                    tag += ", ";
                    tag += kname;
                    tag += ")";
                } else {
                    tag = "(";
                    tag += kname;
                    tag += ")";
                }
            }
            const render::Color4u8 row_col =
                (show_all && is_on) ? accent : render::Color4u8::from_abgr(0xFFC8C8C8u);
            active.push_back({entries[idx].hud_label, std::move(tag), row_col});
        }

        if (!active.empty() || g_window.is_open()) {
            const std::uint8_t bg_alpha = 255;
            const bool show_header = !kb_cfg.disable_header;
            const std::int32_t header_h = show_header ? hud_header_h : 0;
            const std::int32_t row_h = hud_row_h;
            std::int32_t panel_w = 180;
            for (const auto& item : active) {
                const std::int32_t rw = dl.calc_text_size_small(item.name).x +
                                        (item.tag.empty() ? 0 : dl.calc_text_size_small(item.tag).x + 12) +
                                        16;
                panel_w = (std::max)(panel_w, rw);
            }
            const std::int32_t body_h =
                static_cast<std::int32_t>(std::max<std::size_t>(1, active.size())) * row_h + 12;
            update_hud_drag(g_ind_panels[1].drag, {16, g_screen_h / 2 - 40},
                            {panel_w, header_h + body_h});
            const Point2i pos = g_ind_panels[1].drag.pos;

            draw_hud_frame(dl, pos, panel_w, header_h, body_h, show_header, "keybinds", bg_alpha,
                           accent);
            std::int32_t y = pos.y + header_h + 6;
            if (active.empty()) {
                dl.add_text_small({pos.x + 6, y + row_h / 2},
                                  render::Color4u8::from_abgr(0xFF7F7F7Fu), "none active",
                                  render::TextAlign::center_y, render::text_dropshadow);
            } else {
                for (const auto& item : active) {
                    dl.add_text_small({pos.x + 6, y + row_h / 2}, item.color, item.name,
                                      render::TextAlign::center_y, render::text_dropshadow);
                    if (!item.tag.empty()) {
                        dl.add_text_small({pos.x + panel_w - 6, y + row_h / 2}, item.color,
                                          item.tag, render::TextAlign::right_center_y,
                                          render::text_dropshadow);
                    }
                    y += row_h;
                }
            }
        }
    }

    // 2: Exploits HUD (sub_40192380)
    if (g_ind_panels[2].enabled) {
        const auto& exp_cfg = g_ind_panels[2];
        struct ExpMetric {
            std::string_view label;
            float frac{0.0f};
        };
        std::vector<ExpMetric> metrics;
        if (g_mc_ind_exploits) {
            if (g_mc_ind_exploits->is_selected(0)) {
                metrics.push_back(
                    {"tickbase charge", engine::exploits::get_tickbase_charge_fraction()});
            }
            if (g_mc_ind_exploits->is_selected(1)) {
                const bool aa_on = !g_window.is_legit_mode() && cfg_key_active("k264") &&
                                   cfg_index("k315") != 0;
                const float amt = std::clamp(
                    (std::max)(cfg_float("k317", 100.0f), cfg_float("k318", 100.0f)) * 0.01f, 0.0f,
                    1.0f);
                metrics.push_back({"desync", aa_on ? amt : 0.0f});
            }
            if (g_mc_ind_exploits->is_selected(2)) {
                const float fl =
                    !g_window.is_legit_mode() ? engine::exploits::get_fakelag_fraction() : 0.0f;
                metrics.push_back({"fakelag", fl});
            }
            if (g_mc_ind_exploits->is_selected(3)) {
                metrics.push_back(
                    {"break lag comp", (!g_window.is_legit_mode() && cfg_bool("k292") &&
                                        engine::exploits::is_break_lc_active())
                                           ? 1.0f
                                           : 0.0f});
            }
            if (g_mc_ind_exploits->is_selected(4)) {
                const bool bl_on = !g_window.is_legit_mode() && cfg_index("k302") != 0;
                const float bl_val = std::clamp(std::fabs(cfg_float("k303", 0.0f)) / 50.0f, 0.0f, 1.0f);
                metrics.push_back({"body lean", bl_on ? bl_val : 0.0f});
            }
            if (g_mc_ind_exploits->is_selected(5)) {
                const bool pitch_down = !g_window.is_legit_mode() && cfg_key_active("k264") &&
                                        cfg_index("k293") != 0;
                metrics.push_back({"head height", pitch_down ? 0.85f : 0.4f});
            }
        }

        if (!metrics.empty() || g_window.is_open()) {
            const std::uint8_t bg_alpha = static_cast<std::uint8_t>(
                std::clamp((1.0f - exp_cfg.transparency * 0.01f) * 255.0f, 25.0f, 255.0f));
            const bool show_header = !exp_cfg.disable_header;
            const std::int32_t panel_w = 180;
            const std::int32_t header_h = show_header ? hud_header_h : 0;
            const std::int32_t row_h = 22;
            const std::int32_t body_h =
                static_cast<std::int32_t>(std::max<std::size_t>(1, metrics.size())) * row_h + 12;
            update_hud_drag(g_ind_panels[2].drag, {16, g_screen_h / 2 + 80},
                            {panel_w, header_h + body_h});
            const Point2i pos = g_ind_panels[2].drag.pos;

            draw_hud_frame(dl, pos, panel_w, header_h, body_h, show_header, "exploits", bg_alpha,
                           accent);
            std::int32_t y = pos.y + header_h + 6;
            if (metrics.empty()) {
                dl.add_text_small({pos.x + 6, y + 9}, render::Color4u8::from_abgr(0xFF7F7F7Fu),
                                  "none selected", render::TextAlign::center_y,
                                  render::text_dropshadow);
            } else {
                for (const auto& m : metrics) {
                    dl.add_text_small({pos.x + 6, y + 6}, render::Color4u8::from_abgr(0xFFC8C8C8u),
                                      m.label, render::TextAlign::center_y,
                                      render::text_dropshadow);
                    const std::int32_t bar_w = panel_w - 12;
                    dl.add_filled_rounded_rect({pos.x + 6, y + 14}, {bar_w, 4},
                                               render::Color4u8{24, 24, 24, bg_alpha}, 2.0f);
                    const std::int32_t fill_w =
                        static_cast<std::int32_t>(static_cast<float>(bar_w) * m.frac);
                    if (fill_w > 0) {
                        dl.add_filled_rounded_rect({pos.x + 6, y + 14}, {fill_w, 4}, accent, 2.0f);
                    }
                    y += row_h;
                }
            }
        }
    }
}

} // namespace

MenuWindow& get_menu_window() noexcept { return g_window; }
InputState& get_input_state() noexcept { return g_input; }

void ensure_menu_initialized(std::int32_t screen_w, std::int32_t screen_h) noexcept {
    if (screen_w > 0 && screen_h > 0) {
        g_screen_w = screen_w;
        g_screen_h = screen_h;
    }
    if (g_window.initialized()) {
        return;
    }
    build_full_menu();
    g_window.initialize_centered(screen_w, screen_h);
    load_layout_file();
}

void set_spectators(std::vector<std::string> names) noexcept {
    g_spectators = std::move(names);
}

void render_menu(render::DrawListWrapper& dl, float delta_time, float wheel_delta) noexcept {
    for (auto& fb : g_filter_bindings) {
        apply_listbox_filter(fb);
    }

    if (g_row_info_logs) {
        const std::size_t cur_log_tab =
            (std::min)(g_row_info_logs->selected_index(), g_info_logs.size() - 1);
        if (cur_log_tab != g_active_log_tab) {
            save_active_info_log_widgets();
            g_active_log_tab = cur_log_tab;
            load_active_info_log_widgets();
        } else {
            save_active_info_log_widgets();
        }
    }

    if (g_row_ind_type) {
        const std::size_t cur_tab =
            (std::min)(g_row_ind_type->selected_index(), g_ind_panels.size() - 1);
        if (cur_tab != g_active_ind_tab) {
            if (g_cb_ind_enable) g_ind_panels[g_active_ind_tab].enabled = g_cb_ind_enable->checked();
            if (g_sl_ind_alpha) g_ind_panels[g_active_ind_tab].transparency = g_sl_ind_alpha->value();
            if (g_cb_ind_no_header) g_ind_panels[g_active_ind_tab].disable_header = g_cb_ind_no_header->checked();
            g_active_ind_tab = cur_tab;
            if (g_cb_ind_enable) g_cb_ind_enable->set_checked(g_ind_panels[cur_tab].enabled);
            if (g_sl_ind_alpha) g_sl_ind_alpha->set_value(g_ind_panels[cur_tab].transparency);
            if (g_cb_ind_no_header) g_cb_ind_no_header->set_checked(g_ind_panels[cur_tab].disable_header);
        } else {
            if (g_cb_ind_enable) g_ind_panels[cur_tab].enabled = g_cb_ind_enable->checked();
            if (g_sl_ind_alpha) g_ind_panels[cur_tab].transparency = g_sl_ind_alpha->value();
            if (g_cb_ind_no_header) g_ind_panels[cur_tab].disable_header = g_cb_ind_no_header->checked();
        }
    }

    const bool legit = g_window.is_legit_mode();
    if (g_tab_antiaim) {
        g_tab_antiaim->set_visible(!legit);
    }
    for (MenuSubtab* s : g_rage_subtabs) {
        s->set_visible(!legit);
    }
    for (MenuSubtab* s : g_legit_subtabs) {
        s->set_visible(legit);
    }

    for (const auto& rule : g_vis_rules) {
        if (!rule.target) continue;
        bool vis = !rule.gate || rule.gate->checked();
        if (vis) {
            switch (rule.kind) {
            case VisRule::Kind::cb_true:
                vis = rule.ctrl && static_cast<const Checkbox*>(rule.ctrl)->checked();
                break;
            case VisRule::Kind::cmb_nonzero:
                vis = rule.ctrl && static_cast<const Combobox*>(rule.ctrl)->selected_index() != 0;
                break;
            case VisRule::Kind::cmb_eq:
                vis = rule.ctrl && static_cast<const Combobox*>(rule.ctrl)->selected_index() == rule.arg;
                break;
            case VisRule::Kind::row_nonzero:
                vis = rule.ctrl && static_cast<const ButtonRow*>(rule.ctrl)->selected_index() != 0;
                break;
            case VisRule::Kind::mc_any:
                vis = any_multi(static_cast<const MultiCombo*>(rule.ctrl));
                break;
            case VisRule::Kind::mc_bit:
                vis = rule.ctrl && static_cast<const MultiCombo*>(rule.ctrl)->is_selected(rule.arg);
                break;
            case VisRule::Kind::fn:
                vis = rule.fn_ptr && rule.fn_ptr();
                break;
            }
        }
        rule.target->set_visible(vis);
    }

    if (g_aa_state_builder) {
        const std::size_t sel = g_aa_state_builder->selected_index();
        for (std::size_t i = 0; i < g_aa_profiles.size(); ++i) {
            const auto& st = g_aa_profiles[i];
            const bool selected_profile = (sel == i);
            if (st.override_cb) {
                st.override_cb->set_visible(selected_profile);
            }
            const bool active = selected_profile && (i == 0 || (st.override_cb && st.override_cb->checked()));
            if (st.side) st.side->set_visible(active);
            const std::size_t side_idx = st.side ? st.side->selected_index() : 0;
            if (st.default_side) st.default_side->set_visible(active && (side_idx == 4 || side_idx == 5));
            if (st.left_amt) st.left_amt->set_visible(active);
            if (st.right_amt) st.right_amt->set_visible(active);
            if (st.yaw_offset) st.yaw_offset->set_visible(active);
            if (st.add_yaw) st.add_yaw->set_visible(active);
            const bool add_yaw = active && st.add_yaw && st.add_yaw->checked();
            if (st.add_yaw_left) st.add_yaw_left->set_visible(add_yaw);
            if (st.add_yaw_right) st.add_yaw_right->set_visible(add_yaw);
            if (st.modifier) st.modifier->set_visible(active);
            const bool has_modifier = active && st.modifier && st.modifier->selected_index() != 0;
            if (st.jitter_type) st.jitter_type->set_visible(has_modifier);
            if (st.degree) st.degree->set_visible(has_modifier);
            const bool delay_range = active && st.delay_range && st.delay_range->checked();
            if (st.delay_mode) st.delay_mode->set_visible(active);
            if (st.delay_range) st.delay_range->set_visible(active);
            if (st.delay) st.delay->set_visible(active && !delay_range);
            if (st.delay_from) st.delay_from->set_visible(delay_range);
            if (st.delay_to) st.delay_to->set_visible(delay_range);
            if (st.body_yaw) st.body_yaw->set_visible(active);
            const bool body_yaw = active && st.body_yaw && st.body_yaw->checked();
            if (st.body_jitter) st.body_jitter->set_visible(body_yaw);
            if (st.left_limit) st.left_limit->set_visible(body_yaw);
            if (st.right_limit) st.right_limit->set_visible(body_yaw);
        }
    }

    if (g_players_vis_only && g_row_players_team) {
        g_players_vis_only->set_visible(g_row_players_team->selected_index() == 0);
    }

    if (g_row_models) {
        const auto cur_team = current_model_team();
        const bool is_local = (cur_team == 0);
        const bool is_enemy = (cur_team == 1);
        const bool is_friendly = (cur_team == 2);
        const Combobox* active_type =
            is_local ? g_mdl_type_local : (is_enemy ? g_mdl_type_enemy : g_mdl_type_friendly);
        const std::size_t cur_type = current_model_type(cur_team);

        if (!g_mdl_profiles_synced) {
            g_mdl_last_team = cur_team;
            g_mdl_last_type = cur_type;
            save_model_slot(cur_team, cur_type);
            g_mdl_profiles_synced = true;
        } else if (cur_team != g_mdl_last_team || cur_type != g_mdl_last_type) {
            save_model_slot(g_mdl_last_team, g_mdl_last_type);
            load_model_slot(cur_team, cur_type);
            g_mdl_last_team = cur_team;
            g_mdl_last_type = cur_type;
        } else {
            save_model_slot(cur_team, cur_type);
        }

        const bool mdl_on = g_cb_mdl_enable && g_cb_mdl_enable->checked();
        if (g_mdl_disable_occ) g_mdl_disable_occ->set_visible(mdl_on && is_enemy);
        if (g_mdl_type_local) g_mdl_type_local->set_visible(mdl_on && is_local);
        if (g_mdl_type_enemy) g_mdl_type_enemy->set_visible(mdl_on && is_enemy);
        if (g_mdl_type_friendly) g_mdl_type_friendly->set_visible(mdl_on && is_friendly);

        const std::size_t enemy_type = g_mdl_type_enemy ? g_mdl_type_enemy->selected_index() : 0;
        if (g_mdl_interp) g_mdl_interp->set_visible(mdl_on && is_enemy && enemy_type == 2);
        if (g_mdl_recent_hit) g_mdl_recent_hit->set_visible(mdl_on && is_enemy && enemy_type == 3);
        if (g_mdl_expiry) g_mdl_expiry->set_visible(mdl_on && is_enemy && enemy_type == 3);

        const bool is_glow =
            active_type && !active_type->items().empty() &&
            active_type->selected_index() + 1 == active_type->items().size();
        const bool show_glow = mdl_on && is_glow;
        if (g_mdl_glow_style) g_mdl_glow_style->set_visible(show_glow);
        if (g_mdl_glow_col) g_mdl_glow_col->set_visible(show_glow);

        const bool show_mat_style = mdl_on && !is_glow;
        const bool mat_active = show_mat_style && g_mdl_mat_style && g_mdl_mat_style->selected_index() != 0;
        if (g_mdl_mat_style) g_mdl_mat_style->set_visible(show_mat_style);
        for (Element* e : g_mdl_mat_always) {
            if (e) e->set_visible(mat_active);
        }
        if (g_cp_mdl_color) g_cp_mdl_color->set_visible(mat_active);
        if (g_cp_mdl_xqz) g_cp_mdl_xqz->set_visible(mat_active && g_cb_mdl_xqz && g_cb_mdl_xqz->checked());
        if (g_cp_mdl_refl) g_cp_mdl_refl->set_visible(mat_active);
        if (g_cp_mdl_shine) g_cp_mdl_shine->set_visible(mat_active);
        if (g_cp_mdl_glow_ov) g_cp_mdl_glow_ov->set_visible(mat_active);
    }

    if (g_row_ind_type) {
        const bool ind_on = g_cb_ind_enable && g_cb_ind_enable->checked();
        const auto idx = g_row_ind_type->selected_index();
        for (Element* e : g_ind_spec_elems) e->set_visible(ind_on && idx == 0);
        if (g_ind_kb_rage) g_ind_kb_rage->set_visible(ind_on && idx == 1 && !legit);
        if (g_ind_kb_legit) g_ind_kb_legit->set_visible(ind_on && idx == 1 && legit);
        for (Element* e : g_ind_kb_elems) e->set_visible(ind_on && idx == 1);
        for (Element* e : g_ind_exp_elems) e->set_visible(ind_on && idx == 2);
    }

    const render::Color4u8 live_accent =
        g_cp_accent_color ? g_cp_accent_color->animated_color(g_input)
                          : render::Color4u8{193, 154, 164, 255};
    set_accent_color(live_accent);
    const std::uint32_t packed_accent =
        static_cast<std::uint32_t>(live_accent.r) |
        (static_cast<std::uint32_t>(live_accent.g) << 8) |
        (static_cast<std::uint32_t>(live_accent.b) << 16) |
        (static_cast<std::uint32_t>(live_accent.a) << 24);
    g_info_log_accent_abgr.store(packed_accent, std::memory_order_relaxed);
    g_window.set_locked(g_cb_lock_layout && g_cb_lock_layout->checked());
    g_window.set_toggle_key(g_kb_window_toggle ? g_kb_window_toggle->key() : 72);

    if (g_window.is_open()) {
        g_fs_refresh_accum += delta_time;
        if (g_fs_refresh_accum >= 1.0f) {
            g_fs_refresh_accum = 0.0f;
            refresh_config_list();
            refresh_scripts_list();
        }
    } else {
        g_fs_refresh_accum = 1.0f;
    }

    g_input.set_input_allowed(g_window.is_open());
    draw_hud_overlays(dl);
    g_window.update_and_draw(dl, g_input, delta_time, wheel_delta);
    if (g_input.consume_layout_dirty()) {
        save_layout_file();
    }
}

bool cfg_bool(std::string_view key, bool fallback) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::cb)
               ? static_cast<const Checkbox*>(b->ptr)->checked()
               : fallback;
}

float cfg_float(std::string_view key, float fallback) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::sl)
               ? static_cast<const Slider*>(b->ptr)->value()
               : fallback;
}

std::size_t cfg_index(std::string_view key, std::size_t fallback) noexcept {
    const auto* b = find_cfg(key);
    if (!b) return fallback;
    if (b->kind == ConfigBinding::Kind::cmb) return static_cast<const Combobox*>(b->ptr)->selected_index();
    if (b->kind == ConfigBinding::Kind::row) return static_cast<const ButtonRow*>(b->ptr)->selected_index();
    if (b->kind == ConfigBinding::Kind::list) return static_cast<const Listbox*>(b->ptr)->selected_index();
    return fallback;
}

bool cfg_multi(std::string_view key, std::size_t item_idx) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::mc)
               ? static_cast<const MultiCombo*>(b->ptr)->is_selected(item_idx)
               : false;
}

bool cfg_key_active(std::string_view key) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::kb)
               ? static_cast<const Keybind*>(b->ptr)->is_active(g_input)
               : false;
}

bool cfg_key_is_always_on(std::string_view key) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::kb)
               ? (static_cast<const Keybind*>(b->ptr)->mode() == KeybindMode::always_on)
               : false;
}

void poll_all_keybinds() noexcept {
    for (const auto& b : g_cfg_bindings) {
        if (b.kind == ConfigBinding::Kind::kb && b.ptr) {
            static_cast<Keybind*>(b.ptr)->poll_toggle(g_input);
        }
    }
}

render::Color4u8 cfg_color(std::string_view key) noexcept {
    const auto* b = find_cfg(key);
    return (b && b->kind == ConfigBinding::Kind::cp)
               ? static_cast<const ColorPicker*>(b->ptr)->animated_color(g_input)
               : accent_color();
}

ModelChamsProfile get_model_chams_profile(std::size_t team_idx, std::size_t type_idx) noexcept {
    if (team_idx >= 3 || type_idx >= 6) {
        return {};
    }
    ModelChamsProfile p = g_mdl_chams_profiles[team_idx * 6 + type_idx];
    p.enabled = g_mdl_team_enabled[team_idx];
    return p;
}

ModelGlowProfile get_model_glow_profile(std::size_t team_idx) noexcept {
    if (team_idx >= 3) {
        return {};
    }
    ModelGlowProfile g = g_mdl_glow_profiles[team_idx];
    g.enabled = g_mdl_team_enabled[team_idx];
    return g;
}

bool info_log_enabled(InfoLogChannel channel, InfoLogType type) noexcept {
    const std::size_t ch = static_cast<std::size_t>(channel);
    const std::size_t tp = static_cast<std::size_t>(type);
    if (ch >= 2 || tp >= 4) {
        return false;
    }
    return g_info_log_flags[ch][tp].load(std::memory_order_relaxed);
}

void push_info_log(std::vector<InfoLogSegment> segments, bool to_screen, bool to_console,
                   bool truncate_128) noexcept {
    if ((!to_screen && !to_console) || segments.empty()) {
        return;
    }

    if (truncate_128) {
        std::size_t total_len = 0;
        for (auto& seg : segments) {
            if (total_len >= 128) {
                seg.text.clear();
                continue;
            }
            const std::size_t remaining = 128 - total_len;
            if (seg.text.size() > remaining) {
                seg.text.resize(remaining);
            }
            total_len += seg.text.size();
        }
    }

    const auto ac =
        render::Color4u8::from_abgr(g_info_log_accent_abgr.load(std::memory_order_relaxed));

    if (to_console) {
        const auto& cvars = engine::get_cvars();
        if (cvars.raw_interface()) {
            cvars.console_color_printf(ac.r, ac.g, ac.b, 255, "primordial | ");
            for (const auto& seg : segments) {
                if (seg.text.empty()) continue;
                if (seg.accent) {
                    cvars.console_color_printf(ac.r, ac.g, ac.b, 255, seg.text.c_str());
                } else {
                    cvars.console_color_printf(220, 220, 220, 255, seg.text.c_str());
                }
            }
            cvars.console_color_printf(220, 220, 220, 255, "\n");
        }
    }

    if (to_screen) {
        std::scoped_lock lock(g_info_log_mtx);
        g_screen_logs.push_back(ScreenLogEntry{std::move(segments), GetTickCount64()});
        while (g_screen_logs.size() > 32) {
            g_screen_logs.pop_front();
        }
    }
}

void clear_info_logs() noexcept {
    std::scoped_lock lock(g_info_log_mtx);
    g_screen_logs.clear();
}

} // namespace primordial::ui
