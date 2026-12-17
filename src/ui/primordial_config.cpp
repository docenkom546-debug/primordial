#include "primordial/ui/primordial_config.hpp"

#include "primordial/ui/checkbox.hpp"
#include "primordial/ui/color_textbox_widgets.hpp"
#include "primordial/ui/extra_widgets.hpp"
#include "primordial/ui/groupbox.hpp"
#include "primordial/ui/menu_window.hpp"
#include "primordial/ui/widgets.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace primordial::ui {
namespace {

constexpr const char* kBase64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

[[nodiscard]] int b64_val(unsigned char c) noexcept {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

void dump_string(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

void dump_value(std::string& out, const JsonValue& v) {
    if (v.is_null()) {
        out += "null";
    } else if (v.is_bool()) {
        out += v.as_bool() ? "true" : "false";
    } else if (v.is_number()) {
        const double num = v.as_number();
        if (!std::isfinite(num)) {
            out += "0";
        } else if (std::floor(num) == num && num >= -9007199254740992.0 && num <= 9007199254740992.0) {
            out += std::to_string(static_cast<std::int64_t>(num));
        } else {
            std::ostringstream oss;
            oss << std::setprecision(9) << num;
            out += oss.str();
        }
    } else if (v.is_string()) {
        dump_string(out, std::get<std::string>(v.data));
    } else if (v.is_array()) {
        out.push_back('[');
        const auto& arr = std::get<JsonValue::Array>(v.data);
        for (std::size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out.push_back(',');
            dump_value(out, arr[i]);
        }
        out.push_back(']');
    } else if (const auto* obj = v.as_object()) {
        out.push_back('{');
        bool first = true;
        for (const auto& [k, val] : *obj) {
            if (!first) out.push_back(',');
            first = false;
            dump_string(out, k);
            out.push_back(':');
            dump_value(out, val);
        }
        out.push_back('}');
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : src_(src) {}

    bool parse(JsonValue& out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == src_.size();
    }

private:
    static constexpr int kMaxDepth = 64;

    void skip_ws() noexcept {
        while (pos_ < src_.size()) {
            const unsigned char c = static_cast<unsigned char>(src_[pos_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool parse_value(JsonValue& out, int depth) {
        if (depth > kMaxDepth) return false;
        skip_ws();
        if (pos_ >= src_.size()) return false;
        const char c = src_[pos_];
        if (c == '{') return parse_object(out, depth + 1);
        if (c == '[') return parse_array(out, depth + 1);
        if (c == '"') {
            std::string s;
            if (!parse_string(s)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == 't') {
            if (src_.substr(pos_, 4) == "true") {
                pos_ += 4;
                out = JsonValue(true);
                return true;
            }
            return false;
        }
        if (c == 'f') {
            if (src_.substr(pos_, 5) == "false") {
                pos_ += 5;
                out = JsonValue(false);
                return true;
            }
            return false;
        }
        if (c == 'n') {
            if (src_.substr(pos_, 4) == "null") {
                pos_ += 4;
                out = JsonValue(nullptr);
                return true;
            }
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return parse_number(out);
        }
        return false;
    }

    bool parse_object(JsonValue& out, int depth) {
        ++pos_; // '{'
        JsonValue::Object obj;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            out = JsonValue(std::move(obj));
            return true;
        }
        while (pos_ < src_.size()) {
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != '"') return false;
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (pos_ >= src_.size() || src_[pos_] != ':') return false;
            ++pos_;
            JsonValue val;
            if (!parse_value(val, depth)) return false;
            obj.insert_or_assign(std::move(key), std::move(val));
            skip_ws();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (src_[pos_] == '}') {
                ++pos_;
                out = JsonValue(std::move(obj));
                return true;
            }
            return false;
        }
        return false;
    }

    bool parse_array(JsonValue& out, int depth) {
        ++pos_; // '['
        JsonValue::Array arr;
        skip_ws();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            out = JsonValue(std::move(arr));
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue val;
            if (!parse_value(val, depth)) return false;
            arr.push_back(std::move(val));
            skip_ws();
            if (pos_ >= src_.size()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                out = JsonValue(std::move(arr));
                return true;
            }
            return false;
        }
        return false;
    }

    bool parse_string(std::string& out) {
        ++pos_; // '"'
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                const char esc = src_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > src_.size()) return false;
                    unsigned cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = src_[pos_++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
                        else return false;
                    }
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(JsonValue& out) {
        const std::size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size()) return false;
        if (src_[pos_] == '0') {
            ++pos_;
        } else if (src_[pos_] >= '1' && src_[pos_] <= '9') {
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        } else {
            return false;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        const std::string tok(src_.substr(start, pos_ - start));
        char* end_ptr = nullptr;
        const double val = std::strtod(tok.c_str(), &end_ptr);
        if (!end_ptr || end_ptr != tok.c_str() + tok.size()) return false;
        out = JsonValue(val);
        return true;
    }

    std::string_view src_;
    std::size_t pos_{0};
};

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] const JsonValue* find_key_flex(const JsonValue::Object& obj,
                                             std::string_view label) noexcept {
    if (label.empty()) return nullptr;
    if (const auto it = obj.find(label); it != obj.end()) {
        return &it->second;
    }
    for (const auto& [k, v] : obj) {
        if (iequals(k, label)) return &v;
    }
    // A missing state-specific value must not pick up a sibling's setting.
    if (label.find("#aa_s") != std::string_view::npos) return nullptr;
    const std::string_view stripped = strip_hash_suffix(label);
    for (const auto& [k, v] : obj) {
        if (k.find("#aa_s") != std::string::npos) continue;
        if (iequals(strip_hash_suffix(k), stripped)) return &v;
    }
    return nullptr;
}

[[nodiscard]] std::size_t tab_to_manage_idx(std::string_view tab_name) noexcept {
    if (iequals(tab_name, "Aimbot")) return 0;
    if (iequals(tab_name, "Antiaim")) return 1;
    if (iequals(tab_name, "Visuals")) return 2;
    if (iequals(tab_name, "Misc")) return 3;
    if (iequals(tab_name, "Skins")) return 4;
    return 7;
}

[[nodiscard]] bool is_legit_subtab(const MenuSubtab* st,
                                   std::span<MenuSubtab* const> legit_subtabs) noexcept {
    for (const MenuSubtab* ls : legit_subtabs) {
        if (ls == st) return true;
    }
    return false;
}

[[nodiscard]] bool extract_keybind_fields(const JsonValue& node, std::int32_t& out_key,
                                          std::int32_t& out_mode) noexcept {
    const auto* obj = node.as_object();
    if (!obj) return false;
    const JsonValue* k = node.find("key");
    const JsonValue* m = node.find("mode");
    if (k && m && k->is_number() && m->is_number()) {
        out_key = k->as_int();
        out_mode = m->as_int();
        return true;
    }
    // Multi-bind format: {"0": {"<Name>": {"key": ..., "mode": ...}}}
    if (const JsonValue* zero = node.find("0")) {
        if (const auto* zobj = zero->as_object()) {
            for (const auto& [_, inner] : *zobj) {
                if (extract_keybind_fields(inner, out_key, out_mode)) return true;
            }
        }
    }
    return false;
}

[[nodiscard]] bool apply_colorpicker_json(ColorPicker* cp, const JsonValue& node) noexcept {
    if (!cp || !node.is_object()) return false;
    const JsonValue* jr = node.find("r");
    const JsonValue* jg = node.find("g");
    const JsonValue* jb = node.find("b");
    if (!jr || !jg || !jb || !jr->is_number() || !jg->is_number() || !jb->is_number()) {
        return false;
    }
    auto u8 = [&](const char* key, std::uint8_t def) -> std::uint8_t {
        const JsonValue* v = node.find(key);
        if (!v || !v->is_number()) return def;
        return static_cast<std::uint8_t>(std::clamp(v->as_int(), 0, 255));
    };
    const std::uint8_t r = u8("r", 255);
    const std::uint8_t g = u8("g", 255);
    const std::uint8_t b = u8("b", 255);
    const std::uint8_t a = u8("a", 255);
    cp->set_color(render::Color4u8{r, g, b, a});

    const std::uint8_t r2 = u8("p_cr1", r);
    const std::uint8_t g2 = u8("p_cg1", g);
    const std::uint8_t b2 = u8("p_cb1", b);
    const std::uint8_t a2 = u8("p_ca1", a);
    cp->set_color2(render::Color4u8{r2, g2, b2, a2});

    const float r_spd = node.find("rainbow_speed")
                            ? static_cast<float>(node.find("rainbow_speed")->as_number(0.5))
                            : cp->rainbow_speed();
    const float r_sat = node.find("rainbow_saturation")
                            ? static_cast<float>(node.find("rainbow_saturation")->as_number(1.0))
                            : cp->rainbow_sat();
    const float r_val = node.find("rainbow_brightness")
                            ? static_cast<float>(node.find("rainbow_brightness")->as_number(1.0))
                            : cp->rainbow_val();
    const float r_alp = node.find("rainbow_alpha")
                            ? std::clamp(static_cast<float>(node.find("rainbow_alpha")->as_number(255.0)) / 255.0f,
                                         0.0f, 1.0f)
                            : cp->rainbow_alpha();
    const float p_spd = node.find("pulse_speed")
                            ? static_cast<float>(node.find("pulse_speed")->as_number(0.5))
                            : cp->pulse_speed();
    cp->set_rainbow_params(r_spd, r_sat, r_val, r_alp);
    cp->set_pulse_speed(p_spd);

    if (const JsonValue* jm = node.find("mode"); jm && jm->is_number()) {
        cp->set_mode(static_cast<ColorPicker::Mode>(std::clamp(jm->as_int(), 0, 2)));
    }
    return true;
}

[[nodiscard]] bool apply_rgba_json(const JsonValue& node, render::Color4u8& out_c) noexcept {
    if (!node.is_object()) return false;
    const JsonValue* jr = node.find("r");
    const JsonValue* jg = node.find("g");
    const JsonValue* jb = node.find("b");
    if (!jr || !jg || !jb || !jr->is_number() || !jg->is_number() || !jb->is_number()) {
        return false;
    }
    auto u8 = [&](const char* key, std::uint8_t def) -> std::uint8_t {
        const JsonValue* v = node.find(key);
        if (!v || !v->is_number()) return def;
        return static_cast<std::uint8_t>(std::clamp(v->as_int(), 0, 255));
    };
    out_c = render::Color4u8{u8("r", 255), u8("g", 255), u8("b", 255), u8("a", 255)};
    return true;
}

[[nodiscard]] JsonValue serialize_rgba_json(render::Color4u8 c) {
    JsonValue::Object obj;
    obj["r"] = JsonValue(static_cast<int>(c.r));
    obj["g"] = JsonValue(static_cast<int>(c.g));
    obj["b"] = JsonValue(static_cast<int>(c.b));
    obj["a"] = JsonValue(static_cast<int>(c.a));
    return JsonValue(std::move(obj));
}

constexpr const char* kMdlTeamNames[3] = {"local", "enemy", "friendly"};
constexpr std::size_t kMdlChamsTypeCount[3] = {3, 5, 2};
constexpr const char* kMdlChamsTypeNames[3][5] = {
    {"model", "attachment", "desync", nullptr, nullptr},
    {"model", "attachment", "history", "hit", "ragdoll"},
    {"model", "attachment", nullptr, nullptr, nullptr},
};

[[nodiscard]] bool is_shared_models_widget_label(std::string_view lbl) noexcept {
    return iequals(lbl, "Enable") || iequals(lbl, "Type") || iequals(lbl, "Style") ||
           iequals(lbl, "Color") || iequals(lbl, "Show Through Walls") ||
           iequals(lbl, "Reflectivity") || iequals(lbl, "Pearlescence") ||
           iequals(lbl, "Shine") || iequals(lbl, "Rim") ||
           iequals(lbl, "Add Glow Overlay");
}

[[nodiscard]] bool is_shared_info_logs_widget_label(std::string_view lbl) noexcept {
    return iequals(lbl, "Damage") || iequals(lbl, "Hurt") ||
           iequals(lbl, "Purchase") || iequals(lbl, "Aimbot");
}

std::size_t apply_models_profiles_json(const JsonValue::Object& gb_obj,
                                       bool allow_visuals, bool allow_cp,
                                       const PrimordialConfigContext& ctx) {
    if (!ctx.mdl_team_enabled || !ctx.mdl_chams_profiles || !ctx.mdl_glow_profiles) {
        return 0;
    }
    std::size_t applied = 0;

    Combobox* type_combos[3] = {ctx.mdl_type_local, ctx.mdl_type_enemy, ctx.mdl_type_friendly};
    for (std::size_t t = 0; t < 3; ++t) {
        if (allow_visuals) {
            if (const JsonValue* en = find_key_flex(gb_obj, std::string("Enable#") + kMdlTeamNames[t])) {
                if (const JsonValue* act = en->find("is active"); act && act->is_bool()) {
                    (*ctx.mdl_team_enabled)[t] = act->as_bool();
                    ++applied;
                }
            }
            if (type_combos[t]) {
                if (const JsonValue* tp = find_key_flex(gb_obj, std::string("Type#") + kMdlTeamNames[t])) {
                    if (const JsonValue* idx = tp->find("active item"); idx && idx->is_number() && idx->as_int() >= 0) {
                        type_combos[t]->set_selected_index(static_cast<std::size_t>(idx->as_int()));
                        ++applied;
                    }
                }
            }
        }

        auto& glow = (*ctx.mdl_glow_profiles)[t];
        glow.enabled = (*ctx.mdl_team_enabled)[t];
        if (const JsonValue* gj = find_key_flex(gb_obj, std::string("Glow#") + kMdlTeamNames[t])) {
            if (allow_visuals) {
                if (const JsonValue* st = gj->find("Style")) {
                    if (const JsonValue* v = st->find("active item"); v && v->is_number() && v->as_int() >= 0) {
                        glow.style = static_cast<std::size_t>(std::clamp(v->as_int(), 0, 4));
                        ++applied;
                    }
                }
            }
            if (allow_cp) {
                if (const JsonValue* col = gj->find("Color")) {
                    if (apply_rgba_json(*col, glow.color)) ++applied;
                }
            }
        }

        for (std::size_t ti = 0; ti < kMdlChamsTypeCount[t]; ++ti) {
            auto& p = (*ctx.mdl_chams_profiles)[t * 6 + ti];
            p.enabled = (*ctx.mdl_team_enabled)[t];
            const std::string key = std::string(kMdlTeamNames[t]) + "#" + kMdlChamsTypeNames[t][ti];
            const JsonValue* pj = find_key_flex(gb_obj, key);
            if (!pj || !pj->is_object()) continue;

            if (allow_visuals) {
                if (const JsonValue* st = pj->find("Style")) {
                    if (const JsonValue* v = st->find("active item"); v && v->is_number() && v->as_int() >= 0) {
                        p.style = static_cast<std::size_t>(std::clamp(v->as_int(), 0, 6));
                        ++applied;
                    }
                }
                if (const JsonValue* xq = pj->find("Show Through Walls")) {
                    if (const JsonValue* v = xq->find("is active"); v && v->is_bool()) {
                        p.xqz = v->as_bool();
                        ++applied;
                    }
                }
                if (const JsonValue* rf = pj->find("Reflectivity")) {
                    if (const JsonValue* v = rf->find("value"); v && v->is_number()) {
                        p.reflectivity = std::clamp(static_cast<float>(v->as_number()), 0.0f, 100.0f);
                        ++applied;
                    }
                }
                if (const JsonValue* pr = pj->find("Pearlescence")) {
                    if (const JsonValue* v = pr->find("value"); v && v->is_number()) {
                        p.pearlescence = std::clamp(static_cast<float>(v->as_number()), -100.0f, 100.0f);
                        ++applied;
                    }
                }
                if (const JsonValue* sh = pj->find("Shine")) {
                    if (const JsonValue* v = sh->find("value"); v && v->is_number()) {
                        p.shine = std::clamp(static_cast<float>(v->as_number()), 0.0f, 100.0f);
                        ++applied;
                    }
                }
                if (const JsonValue* rm = pj->find("Rim")) {
                    if (const JsonValue* v = rm->find("value"); v && v->is_number()) {
                        p.rim = std::clamp(static_cast<float>(v->as_number()), 0.0f, 100.0f);
                        ++applied;
                    }
                }
                if (const JsonValue* go = pj->find("Add Glow Overlay")) {
                    if (const JsonValue* v = go->find("is active"); v && v->is_bool()) {
                        p.glow_overlay = v->as_bool();
                        ++applied;
                    }
                }
            }
            if (allow_cp) {
                if (const JsonValue* c = pj->find("Color"); c && apply_rgba_json(*c, p.color)) ++applied;
                if (const JsonValue* c = pj->find("XQZ Color"); c && apply_rgba_json(*c, p.xqz_color)) ++applied;
                if (const JsonValue* c = pj->find("Reflectivity Color"); c && apply_rgba_json(*c, p.refl_color)) ++applied;
                if (const JsonValue* c = pj->find("Shine Color"); c && apply_rgba_json(*c, p.shine_color)) ++applied;
                if (const JsonValue* c = pj->find("Glow Overlay Color"); c && apply_rgba_json(*c, p.glow_ov_color)) ++applied;
            }
        }
    }
    return applied;
}

void serialize_models_profiles_json(JsonValue::Object& gb_obj,
                                    bool allow_visuals, bool allow_cp,
                                    const PrimordialConfigContext& ctx) {
    if (!ctx.mdl_team_enabled || !ctx.mdl_chams_profiles || !ctx.mdl_glow_profiles) {
        return;
    }
    Combobox* type_combos[3] = {ctx.mdl_type_local, ctx.mdl_type_enemy, ctx.mdl_type_friendly};

    for (std::size_t t = 0; t < 3; ++t) {
        if (allow_visuals) {
            JsonValue en = JsonValue::make_object();
            (*en.as_object())["is active"] = JsonValue((*ctx.mdl_team_enabled)[t]);
            gb_obj[std::string("Enable#") + kMdlTeamNames[t]] = std::move(en);

            if (type_combos[t]) {
                JsonValue tp = JsonValue::make_object();
                (*tp.as_object())["active item"] = JsonValue(static_cast<int>(type_combos[t]->selected_index()));
                gb_obj[std::string("Type#") + kMdlTeamNames[t]] = std::move(tp);
            }
        }

        if (allow_visuals || allow_cp) {
            const std::string glow_key = std::string("Glow#") + kMdlTeamNames[t];
            JsonValue glow_val = JsonValue::make_object();
            if (const auto it = gb_obj.find(glow_key); it != gb_obj.end() && it->second.is_object()) {
                glow_val = it->second;
            }
            auto& glow_obj = *glow_val.as_object();
            const auto& glow = (*ctx.mdl_glow_profiles)[t];
            if (allow_visuals) {
                JsonValue st = JsonValue::make_object();
                (*st.as_object())["active item"] = JsonValue(static_cast<int>(glow.style));
                glow_obj["Style"] = std::move(st);
            }
            if (allow_cp) {
                glow_obj["Color"] = serialize_rgba_json(glow.color);
            }
            gb_obj[glow_key] = std::move(glow_val);
        }

        for (std::size_t ti = 0; ti < kMdlChamsTypeCount[t]; ++ti) {
            if (!allow_visuals && !allow_cp) continue;
            const std::string key = std::string(kMdlTeamNames[t]) + "#" + kMdlChamsTypeNames[t][ti];
            JsonValue slot_val = JsonValue::make_object();
            if (const auto it = gb_obj.find(key); it != gb_obj.end() && it->second.is_object()) {
                slot_val = it->second;
            }
            auto& slot_obj = *slot_val.as_object();
            const auto& p = (*ctx.mdl_chams_profiles)[t * 6 + ti];

            if (allow_visuals) {
                auto put_bool = [&](const char* k, bool val) {
                    JsonValue o = JsonValue::make_object();
                    (*o.as_object())["is active"] = JsonValue(val);
                    slot_obj[k] = std::move(o);
                };
                auto put_num = [&](const char* k, float val) {
                    JsonValue o = JsonValue::make_object();
                    (*o.as_object())["value"] = JsonValue(val);
                    slot_obj[k] = std::move(o);
                };
                JsonValue st = JsonValue::make_object();
                (*st.as_object())["active item"] = JsonValue(static_cast<int>(p.style));
                slot_obj["Style"] = std::move(st);
                put_bool("Show Through Walls", p.xqz);
                put_num("Reflectivity", p.reflectivity);
                put_num("Pearlescence", p.pearlescence);
                put_num("Shine", p.shine);
                put_num("Rim", p.rim);
                put_bool("Add Glow Overlay", p.glow_overlay);
            }
            if (allow_cp) {
                slot_obj["Color"] = serialize_rgba_json(p.color);
                slot_obj["XQZ Color"] = serialize_rgba_json(p.xqz_color);
                slot_obj["Reflectivity Color"] = serialize_rgba_json(p.refl_color);
                slot_obj["Shine Color"] = serialize_rgba_json(p.shine_color);
                slot_obj["Glow Overlay Color"] = serialize_rgba_json(p.glow_ov_color);
            }
            gb_obj[key] = std::move(slot_val);
        }
    }
}

[[nodiscard]] JsonValue serialize_colorpicker_json(const ColorPicker* cp) {
    JsonValue::Object obj;
    const auto c = cp->color();
    const auto c2 = cp->color2();
    obj["r"] = JsonValue(static_cast<int>(c.r));
    obj["g"] = JsonValue(static_cast<int>(c.g));
    obj["b"] = JsonValue(static_cast<int>(c.b));
    obj["a"] = JsonValue(static_cast<int>(c.a));
    obj["mode"] = JsonValue(static_cast<int>(cp->mode()));
    obj["p_cr"] = JsonValue(static_cast<int>(c.r));
    obj["p_cg"] = JsonValue(static_cast<int>(c.g));
    obj["p_cb"] = JsonValue(static_cast<int>(c.b));
    obj["p_ca"] = JsonValue(static_cast<int>(c.a));
    obj["p_cr1"] = JsonValue(static_cast<int>(c2.r));
    obj["p_cg1"] = JsonValue(static_cast<int>(c2.g));
    obj["p_cb1"] = JsonValue(static_cast<int>(c2.b));
    obj["p_ca1"] = JsonValue(static_cast<int>(c2.a));
    obj["pulse_speed"] = JsonValue(cp->pulse_speed());
    obj["rainbow_speed"] = JsonValue(cp->rainbow_speed());
    obj["rainbow_saturation"] = JsonValue(cp->rainbow_sat());
    obj["rainbow_brightness"] = JsonValue(cp->rainbow_val());
    obj["rainbow_alpha"] = JsonValue(static_cast<int>(std::lround(std::clamp(cp->rainbow_alpha(), 0.0f, 1.0f) * 255.0f)));
    return JsonValue(std::move(obj));
}

std::size_t apply_inline_children(Element* parent, const JsonValue::Object& elem_obj,
                                  const PrimordialConfigContext& ctx) {
    std::size_t applied = 0;
    const bool allow_kb = !ctx.manage_allows || ctx.manage_allows(5);
    const bool allow_cp = !ctx.manage_allows || ctx.manage_allows(6);

    for (Element* child : parent->inline_children()) {
        if (!child) continue;
        if (auto* kb = dynamic_cast<Keybind*>(child)) {
            if (!allow_kb) continue;
            std::int32_t key = 0;
            std::int32_t mode = 4;
            bool found = false;
            if (const JsonValue* kb_node = find_key_flex(elem_obj, kb->label())) {
                found = extract_keybind_fields(*kb_node, key, mode);
            }
            if (!found) {
                for (const auto& [_, v] : elem_obj) {
                    if (extract_keybind_fields(v, key, mode)) {
                        found = true;
                        break;
                    }
                }
            }
            if (found) {
                kb->set_key(key);
                kb->set_mode(static_cast<KeybindMode>(std::clamp(mode, 0, 4)));
                ++applied;
            }
        } else if (auto* cp = dynamic_cast<ColorPicker*>(child)) {
            if (!allow_cp) continue;
            bool found = false;
            if (const JsonValue* cp_node = find_key_flex(elem_obj, cp->label())) {
                found = apply_colorpicker_json(cp, *cp_node);
            }
            if (!found) {
                for (const auto& [_, v] : elem_obj) {
                    if (apply_colorpicker_json(cp, v)) {
                        found = true;
                        break;
                    }
                }
            }
            if (found) ++applied;
        }
    }
    return applied;
}

std::size_t apply_groupbox_json(Groupbox* gb, const JsonValue::Object& gb_obj,
                                bool allow_section, const PrimordialConfigContext& ctx) {
    std::size_t applied = 0;
    const bool is_models_gb = iequals(gb->title(), "Models");
    const bool is_info_logs_gb = iequals(gb->title(), "Info Logs");
    for (Element* elem : gb->elements()) {
        if (!elem) continue;

        if (elem->is_group_container()) {
            if (auto* sub_gb = dynamic_cast<Groupbox*>(elem)) {
                if (const JsonValue* sub_node = find_key_flex(gb_obj, sub_gb->title())) {
                    if (const auto* sub_obj = sub_node->as_object()) {
                        applied += apply_groupbox_json(sub_gb, *sub_obj, allow_section, ctx);
                    }
                }
            }
            continue;
        }

        const std::string_view lbl = elem->label();
        if (lbl.empty()) continue;
        if (is_models_gb && is_shared_models_widget_label(lbl)) continue;
        if (is_info_logs_gb && is_shared_info_logs_widget_label(lbl)) continue;

        const JsonValue* elem_node = find_key_flex(gb_obj, lbl);
        if (!elem_node) continue;
        const auto* elem_obj = elem_node->as_object();
        if (!elem_obj) continue;

        if (allow_section) {
            if (auto* cb = dynamic_cast<Checkbox*>(elem)) {
                if (const JsonValue* v = elem_node->find("is active"); v && v->is_bool()) {
                    cb->set_checked(v->as_bool());
                    ++applied;
                }
            } else if (auto* sl = dynamic_cast<Slider*>(elem)) {
                if (const JsonValue* v = elem_node->find("value"); v && v->is_number()) {
                    sl->set_value(static_cast<float>(v->as_number()));
                    ++applied;
                }
            } else if (auto* cmb = dynamic_cast<Combobox*>(elem)) {
                if (const JsonValue* v = elem_node->find("active item"); v && v->is_number()) {
                    const int idx = v->as_int();
                    if (idx >= 0) {
                        cmb->set_selected_index(static_cast<std::size_t>(idx));
                        ++applied;
                    }
                }
            } else if (auto* lb = dynamic_cast<Listbox*>(elem)) {
                if (const JsonValue* v = elem_node->find("active item"); v && v->is_number()) {
                    const int idx = v->as_int();
                    if (idx >= 0) {
                        lb->set_selected_index(static_cast<std::size_t>(idx));
                        ++applied;
                    }
                }
            } else if (auto* mc = dynamic_cast<MultiCombo*>(elem)) {
                const auto& items = mc->items();
                for (std::size_t i = 0; i < items.size(); ++i) {
                    if (const JsonValue* item_node = find_key_flex(*elem_obj, items[i].first)) {
                        if (const JsonValue* act = item_node->find("is active"); act && act->is_bool()) {
                            mc->set_selected(i, act->as_bool());
                            ++applied;
                        }
                    }
                }
            }
        }

        if (!elem->inline_children().empty()) {
            applied += apply_inline_children(elem, *elem_obj, ctx);
        }
    }
    return applied;
}

void serialize_groupbox_json(Groupbox* gb, JsonValue::Object& gb_obj,
                             bool allow_section, const PrimordialConfigContext& ctx) {
    const bool allow_kb = !ctx.manage_allows || ctx.manage_allows(5);
    const bool allow_cp = !ctx.manage_allows || ctx.manage_allows(6);
    const bool is_models_gb = iequals(gb->title(), "Models");
    const bool is_info_logs_gb = iequals(gb->title(), "Info Logs");

    for (Element* elem : gb->elements()) {
        if (!elem) continue;
        if (elem->is_group_container()) {
            if (auto* sub_gb = dynamic_cast<Groupbox*>(elem)) {
                JsonValue& sub_val = gb_obj[sub_gb->title()];
                if (!sub_val.is_object()) sub_val = JsonValue::make_object();
                auto& sub_obj = *sub_val.as_object();
                sub_obj["column"] = JsonValue(-1);
                sub_obj["order"] = JsonValue(-1);
                sub_obj["is collapsed"] = JsonValue(false);
                serialize_groupbox_json(sub_gb, sub_obj, allow_section, ctx);
            }
            continue;
        }

        const std::string_view lbl = elem->label();
        if (lbl.empty() || dynamic_cast<Button*>(elem) || dynamic_cast<ButtonRow*>(elem) ||
            dynamic_cast<Textbox*>(elem)) {
            continue;
        }
        // Skip Config tab's own config selector/manage widgets
        if (iequals(gb->title(), "Config")) continue;
        if (is_models_gb && is_shared_models_widget_label(lbl)) continue;
        if (is_info_logs_gb && is_shared_info_logs_widget_label(lbl)) continue;

        JsonValue elem_val = JsonValue::make_object();
        if (const auto it = gb_obj.find(lbl); it != gb_obj.end() && it->second.is_object()) {
            elem_val = it->second;
        }
        auto& elem_obj = *elem_val.as_object();
        bool wrote_anything = false;

        if (allow_section) {
            if (const auto* cb = dynamic_cast<const Checkbox*>(elem)) {
                elem_obj["is active"] = JsonValue(cb->checked());
                wrote_anything = true;
            } else if (const auto* sl = dynamic_cast<const Slider*>(elem)) {
                elem_obj["value"] = JsonValue(sl->value());
                wrote_anything = true;
            } else if (const auto* cmb = dynamic_cast<const Combobox*>(elem)) {
                elem_obj["active item"] = JsonValue(static_cast<int>(cmb->selected_index()));
                wrote_anything = true;
            } else if (const auto* lb = dynamic_cast<const Listbox*>(elem)) {
                elem_obj["active item"] = JsonValue(static_cast<int>(lb->selected_index()));
                wrote_anything = true;
            } else if (const auto* mc = dynamic_cast<const MultiCombo*>(elem)) {
                for (const auto& [name, sel] : mc->items()) {
                    JsonValue item_obj = JsonValue::make_object();
                    (*item_obj.as_object())["is active"] = JsonValue(sel);
                    elem_obj[name] = std::move(item_obj);
                }
                wrote_anything = true;
            }
        }

        for (Element* child : elem->inline_children()) {
            if (!child) continue;
            if (const auto* kb = dynamic_cast<const Keybind*>(child)) {
                if (!allow_kb) continue;
                JsonValue kb_obj = JsonValue::make_object();
                (*kb_obj.as_object())["key"] = JsonValue(kb->key());
                (*kb_obj.as_object())["mode"] = JsonValue(static_cast<int>(kb->mode()));
                elem_obj[std::string(kb->label())] = std::move(kb_obj);
                wrote_anything = true;
            } else if (const auto* cp = dynamic_cast<const ColorPicker*>(child)) {
                if (!allow_cp) continue;
                elem_obj[std::string(cp->label())] = serialize_colorpicker_json(cp);
                wrote_anything = true;
            }
        }

        if (wrote_anything) {
            gb_obj[std::string(lbl)] = std::move(elem_val);
        }
    }
}

} // namespace

std::string JsonValue::dump() const {
    std::string out;
    dump_value(out, *this);
    return out;
}

bool base64_decode(std::string_view encoded, std::string& decoded) {
    decoded.clear();
    decoded.reserve((encoded.size() * 3) / 4);
    int val = 0;
    int valb = -8;
    for (unsigned char c : encoded) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') break;
        const int d = b64_val(c);
        if (d < 0) return false;
        val = (val << 6) | d;
        valb += 6;
        if (valb >= 0) {
            decoded.push_back(static_cast<char>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return !decoded.empty();
}

std::string base64_encode(std::string_view raw) {
    std::string out;
    out.reserve(((raw.size() + 2) / 3) * 4);
    int val = 0;
    int valb = -6;
    for (unsigned char c : raw) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(kBase64Alphabet[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) {
        out.push_back(kBase64Alphabet[((val << 8) >> (valb + 8)) & 0x3F]);
    }
    while (out.size() % 4 != 0) {
        out.push_back('=');
    }
    return out;
}

bool parse_json(std::string_view text, JsonValue& out) {
    JsonParser parser(text);
    return parser.parse(out);
}

bool decode_primordial_config(std::string_view raw_file, JsonValue& out_root) {
    std::size_t start = 0;
    if (raw_file.size() >= 3 &&
        static_cast<unsigned char>(raw_file[0]) == 0xEF &&
        static_cast<unsigned char>(raw_file[1]) == 0xBB &&
        static_cast<unsigned char>(raw_file[2]) == 0xBF) {
        start = 3;
    }
    while (start < raw_file.size() &&
           std::isspace(static_cast<unsigned char>(raw_file[start])) != 0) {
        ++start;
    }
    if (start >= raw_file.size()) return false;
    const std::string_view trimmed = raw_file.substr(start);

    if (trimmed.front() == '{') {
        if (!parse_json(trimmed, out_root)) return false;
    } else {
        std::string decoded;
        if (!base64_decode(trimmed, decoded)) return false;
        if (!parse_json(decoded, out_root)) return false;
    }

    const JsonValue* primo = out_root.find("primordial");
    return primo && primo->is_object();
}

std::string encode_primordial_config(const JsonValue& root) {
    return base64_encode(root.dump());
}

std::size_t apply_primordial_config(const JsonValue& root, const PrimordialConfigContext& ctx) {
    if (!ctx.window) return 0;
    const JsonValue* primo = root.find("primordial");
    if (!primo || !primo->is_object()) return 0;
    const auto& primo_obj = *primo->as_object();

    std::size_t applied = 0;
    const bool allow_aimbot = !ctx.manage_allows || ctx.manage_allows(0);
    const bool allow_misc = !ctx.manage_allows || ctx.manage_allows(3);

    if (allow_aimbot) {
        if (const JsonValue* lm = root.find("legit_mode"); lm && lm->is_bool()) {
            ctx.window->set_legit_mode(lm->as_bool());
            ++applied;
        }
    }

    if (allow_misc) {
        const JsonValue* sx = primo->find("size_x");
        const JsonValue* sy = primo->find("size_y");
        if (sx && sy && sx->is_number() && sy->is_number()) {
            ctx.window->apply_loaded_size_centered(
                Point2i{sx->as_int(), sy->as_int()}, ctx.screen_w, ctx.screen_h);
        }

        static constexpr const char* kIndKeys[3] = {"spectators", "keybinds", "exploits"};
        for (std::size_t i = 0; i < 3; ++i) {
            if (const JsonValue* ind = root.find(kIndKeys[i]); ind && ind->is_object()) {
                const JsonValue* px = ind->find("pos_x");
                const JsonValue* py = ind->find("pos_y");
                if (px && py && px->is_number() && py->is_number()) {
                    if (ctx.indicators[i].pos_x) {
                        *ctx.indicators[i].pos_x = std::clamp(px->as_int(), 0, (std::max)(0, ctx.screen_w - 120));
                    }
                    if (ctx.indicators[i].pos_y) {
                        *ctx.indicators[i].pos_y = std::clamp(py->as_int(), 0, (std::max)(0, ctx.screen_h - 40));
                    }
                    if (ctx.indicators[i].pos_initialized) {
                        *ctx.indicators[i].pos_initialized = true;
                    }
                }
            }
        }
    }

    const JsonValue* alt_node = primo->find("alt");
    const JsonValue::Object* alt_obj = alt_node ? alt_node->as_object() : nullptr;

    for (const auto& tslot : ctx.window->tabs()) {
        if (!tslot.tab) continue;
        const std::string& tab_name = tslot.tab->name();
        if (iequals(tab_name, "Scripts")) continue;

        const std::size_t manage_idx = tab_to_manage_idx(tab_name);
        const bool allow_section = !ctx.manage_allows || ctx.manage_allows(manage_idx);

        const JsonValue* tab_json = find_key_flex(primo_obj, tab_name);
        const JsonValue* alt_tab_json = alt_obj ? find_key_flex(*alt_obj, tab_name) : nullptr;

        for (const auto& sslot : tslot.tab->subtabs()) {
            if (!sslot.subtab) continue;
            const bool is_legit = is_legit_subtab(sslot.subtab, ctx.legit_subtabs);
            const JsonValue* parent_tab_json = is_legit ? alt_tab_json : tab_json;
            if (!parent_tab_json || !parent_tab_json->is_object()) continue;

            const JsonValue* sub_json = find_key_flex(*parent_tab_json->as_object(), sslot.subtab->name());
            if (!sub_json || !sub_json->is_object()) continue;
            const auto& sub_obj = *sub_json->as_object();

            for (const auto& gslot : sslot.subtab->groups()) {
                if (!gslot.groupbox) continue;
                const JsonValue* gb_json = find_key_flex(sub_obj, gslot.groupbox->title());
                if (!gb_json || !gb_json->is_object()) continue;
                const auto& gb_obj = *gb_json->as_object();

                // Special handling for Misc -> Main -> Info Logs per-tab channels (Screen / Console)
                if (allow_misc && ctx.info_logs && iequals(tab_name, "Misc") &&
                    iequals(sslot.subtab->name(), "Main") &&
                    iequals(gslot.groupbox->title(), "Info Logs")) {
                    static constexpr const char* kChannelSuffix[2] = {"#screen", "#console"};
                    static constexpr const char* kLogNames[4] = {"Damage", "Hurt", "Purchase", "Aimbot"};
                    for (std::size_t ch = 0; ch < 2; ++ch) {
                        for (std::size_t tp = 0; tp < 4; ++tp) {
                            const JsonValue* node = find_key_flex(
                                gb_obj, std::string(kLogNames[tp]) + kChannelSuffix[ch]);
                            if (!node && ch == 0) {
                                node = find_key_flex(gb_obj, kLogNames[tp]);
                            }
                            if (node) {
                                if (const JsonValue* act = node->find("is active");
                                    act && act->is_bool()) {
                                    (*ctx.info_logs)[ch][tp] = act->as_bool();
                                    ++applied;
                                }
                            }
                        }
                    }
                }

                // Special handling for Misc -> Main -> Indicators per-tab panels
                if (allow_misc && iequals(tab_name, "Misc") && iequals(sslot.subtab->name(), "Main") &&
                    iequals(gslot.groupbox->title(), "Indicators")) {
                    static constexpr const char* kSuffix[3] = {"#spectators", "#keybinds", "#exploits"};
                    for (std::size_t i = 0; i < 3; ++i) {
                        if (const JsonValue* en = find_key_flex(gb_obj, std::string("Enable") + kSuffix[i])) {
                            if (const JsonValue* act = en->find("is active"); act && act->is_bool() && ctx.indicators[i].enabled) {
                                *ctx.indicators[i].enabled = act->as_bool();
                                ++applied;
                            }
                        }
                        if (const JsonValue* tr = find_key_flex(gb_obj, std::string("Transparency") + kSuffix[i])) {
                            if (const JsonValue* val = tr->find("value"); val && val->is_number() && ctx.indicators[i].transparency) {
                                *ctx.indicators[i].transparency = std::clamp(static_cast<float>(val->as_number()), 0.0f, 100.0f);
                                ++applied;
                            }
                        }
                        if (const JsonValue* nh = find_key_flex(gb_obj, std::string("Disable Header") + kSuffix[i])) {
                            if (const JsonValue* act = nh->find("is active"); act && act->is_bool() && ctx.indicators[i].disable_header) {
                                *ctx.indicators[i].disable_header = act->as_bool();
                                ++applied;
                            }
                        }
                    }
                }

                if (iequals(tab_name, "Visuals") && iequals(sslot.subtab->name(), "ESP") &&
                    iequals(gslot.groupbox->title(), "Models")) {
                    const bool allow_cp = !ctx.manage_allows || ctx.manage_allows(6);
                    applied += apply_models_profiles_json(gb_obj, allow_section, allow_cp, ctx);
                }

                applied += apply_groupbox_json(gslot.groupbox, gb_obj, allow_section, ctx);
            }

            // Apply groupbox column/order layout when Misc is allowed
            if (allow_misc && !sslot.subtab->auto_balance()) {
                const auto& defs = sslot.subtab->default_groups();
                if (!defs.empty()) {
                    struct OrderedSlot {
                        GroupboxSlot slot;
                        std::int32_t order;
                        std::size_t def_idx;
                    };
                    std::vector<OrderedSlot> ordered;
                    ordered.reserve(defs.size());
                    bool any_layout = false;
                    for (std::size_t di = 0; di < defs.size(); ++di) {
                        if (!defs[di].groupbox) continue;
                        std::int32_t col = defs[di].column;
                        std::int32_t ord = static_cast<std::int32_t>(di);
                        if (const JsonValue* gb_json = find_key_flex(sub_obj, defs[di].groupbox->title())) {
                            if (const JsonValue* jc = gb_json->find("column"); jc && jc->is_number() && jc->as_int() >= 0) {
                                col = std::clamp(jc->as_int(), 0, 3);
                                any_layout = true;
                            }
                            if (const JsonValue* jo = gb_json->find("order"); jo && jo->is_number() && jo->as_int() >= 0) {
                                ord = jo->as_int();
                                any_layout = true;
                            }
                        }
                        ordered.push_back({GroupboxSlot{defs[di].groupbox, col}, ord, di});
                    }
                    if (any_layout) {
                        std::stable_sort(ordered.begin(), ordered.end(),
                                         [](const OrderedSlot& a, const OrderedSlot& b) {
                                             if (a.slot.column != b.slot.column) return a.slot.column < b.slot.column;
                                             if (a.order != b.order) return a.order < b.order;
                                             return a.def_idx < b.def_idx;
                                         });
                        std::vector<GroupboxSlot> reordered;
                        reordered.reserve(ordered.size());
                        for (const auto& o : ordered) reordered.push_back(o.slot);
                        sslot.subtab->set_groups(std::move(reordered));
                    }
                }
            }
        }
    }

    return applied;
}

void serialize_primordial_config(JsonValue& root, const PrimordialConfigContext& ctx) {
    if (!ctx.window) return;
    if (!root.is_object()) root = JsonValue::make_object();
    auto& root_obj = *root.as_object();

    JsonValue& primo_val = root_obj["primordial"];
    if (!primo_val.is_object()) primo_val = JsonValue::make_object();
    auto& primo_obj = *primo_val.as_object();

    const bool allow_aimbot = !ctx.manage_allows || ctx.manage_allows(0);
    const bool allow_misc = !ctx.manage_allows || ctx.manage_allows(3);

    root_obj["screen_size_x"] = JsonValue(ctx.screen_w);
    root_obj["screen_size_y"] = JsonValue(ctx.screen_h);
    if (!root_obj.contains("scripts")) root_obj["scripts"] = JsonValue::make_array();

    if (allow_aimbot) {
        root_obj["legit_mode"] = JsonValue(ctx.window->is_legit_mode());
    }
    if (allow_misc) {
        const Point2i wsz = ctx.window->size();
        primo_obj["size_x"] = JsonValue(wsz.x);
        primo_obj["size_y"] = JsonValue(wsz.y);

        static constexpr const char* kIndKeys[3] = {"spectators", "keybinds", "exploits"};
        for (std::size_t i = 0; i < 3; ++i) {
            if (ctx.indicators[i].pos_initialized && *ctx.indicators[i].pos_initialized &&
                ctx.indicators[i].pos_x && ctx.indicators[i].pos_y) {
                JsonValue ind = JsonValue::make_object();
                (*ind.as_object())["pos_x"] = JsonValue(*ctx.indicators[i].pos_x);
                (*ind.as_object())["pos_y"] = JsonValue(*ctx.indicators[i].pos_y);
                root_obj[kIndKeys[i]] = std::move(ind);
            }
        }
    }

    for (const auto& tslot : ctx.window->tabs()) {
        if (!tslot.tab) continue;
        const std::string& tab_name = tslot.tab->name();
        if (iequals(tab_name, "Scripts")) continue;

        const std::size_t manage_idx = tab_to_manage_idx(tab_name);
        const bool allow_section = !ctx.manage_allows || ctx.manage_allows(manage_idx);

        for (const auto& sslot : tslot.tab->subtabs()) {
            if (!sslot.subtab) continue;
            const bool is_legit = is_legit_subtab(sslot.subtab, ctx.legit_subtabs);

            JsonValue* tab_val = nullptr;
            if (is_legit) {
                JsonValue& alt_val = primo_obj["alt"];
                if (!alt_val.is_object()) alt_val = JsonValue::make_object();
                tab_val = &(*alt_val.as_object())[tab_name];
            } else {
                tab_val = &primo_obj[tab_name];
            }
            if (!tab_val->is_object()) *tab_val = JsonValue::make_object();

            JsonValue& sub_val = (*tab_val->as_object())[sslot.subtab->name()];
            if (!sub_val.is_object()) sub_val = JsonValue::make_object();
            auto& sub_obj = *sub_val.as_object();

            std::array<std::int32_t, 4> col_orders{};
            for (const auto& gslot : sslot.subtab->groups()) {
                if (!gslot.groupbox) continue;
                JsonValue& gb_val = sub_obj[gslot.groupbox->title()];
                if (!gb_val.is_object()) gb_val = JsonValue::make_object();
                auto& gb_obj = *gb_val.as_object();

                const std::int32_t col = std::clamp(gslot.column, 0, 3);
                gb_obj["column"] = JsonValue(col);
                gb_obj["order"] = JsonValue(col_orders[static_cast<std::size_t>(col)]++);
                gb_obj["is collapsed"] = JsonValue(false);

                if (allow_misc && ctx.info_logs && iequals(tab_name, "Misc") &&
                    iequals(sslot.subtab->name(), "Main") &&
                    iequals(gslot.groupbox->title(), "Info Logs")) {
                    static constexpr const char* kChannelSuffix[2] = {"#screen", "#console"};
                    static constexpr const char* kLogNames[4] = {"Damage", "Hurt", "Purchase", "Aimbot"};
                    for (std::size_t ch = 0; ch < 2; ++ch) {
                        for (std::size_t tp = 0; tp < 4; ++tp) {
                            JsonValue v = JsonValue::make_object();
                            (*v.as_object())["is active"] = JsonValue((*ctx.info_logs)[ch][tp]);
                            gb_obj[std::string(kLogNames[tp]) + kChannelSuffix[ch]] = std::move(v);
                        }
                    }
                }

                if (allow_misc && iequals(tab_name, "Misc") && iequals(sslot.subtab->name(), "Main") &&
                    iequals(gslot.groupbox->title(), "Indicators")) {
                    static constexpr const char* kSuffix[3] = {"#spectators", "#keybinds", "#exploits"};
                    for (std::size_t i = 0; i < 3; ++i) {
                        if (ctx.indicators[i].enabled) {
                            JsonValue v = JsonValue::make_object();
                            (*v.as_object())["is active"] = JsonValue(*ctx.indicators[i].enabled);
                            gb_obj[std::string("Enable") + kSuffix[i]] = std::move(v);
                        }
                        if (ctx.indicators[i].transparency) {
                            JsonValue v = JsonValue::make_object();
                            (*v.as_object())["value"] = JsonValue(*ctx.indicators[i].transparency);
                            gb_obj[std::string("Transparency") + kSuffix[i]] = std::move(v);
                        }
                        if (ctx.indicators[i].disable_header) {
                            JsonValue v = JsonValue::make_object();
                            (*v.as_object())["is active"] = JsonValue(*ctx.indicators[i].disable_header);
                            gb_obj[std::string("Disable Header") + kSuffix[i]] = std::move(v);
                        }
                    }
                }

                if (iequals(tab_name, "Visuals") && iequals(sslot.subtab->name(), "ESP") &&
                    iequals(gslot.groupbox->title(), "Models")) {
                    const bool allow_cp = !ctx.manage_allows || ctx.manage_allows(6);
                    serialize_models_profiles_json(gb_obj, allow_section, allow_cp, ctx);
                }

                serialize_groupbox_json(gslot.groupbox, gb_obj, allow_section, ctx);
            }
        }
    }
}

} // namespace primordial::ui
