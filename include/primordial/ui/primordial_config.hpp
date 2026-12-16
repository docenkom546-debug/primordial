#pragma once

#include "primordial/ui/menu_bootstrap.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace primordial::ui {

class Combobox;
class MenuSubtab;
class MenuWindow;

struct JsonValue {
    using Object = std::map<std::string, JsonValue, std::less<>>;
    using Array = std::vector<JsonValue>;

    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> data{nullptr};

    JsonValue() = default;
    JsonValue(std::nullptr_t) : data(nullptr) {}
    JsonValue(bool v) : data(v) {}
    JsonValue(int v) : data(static_cast<double>(v)) {}
    JsonValue(std::int64_t v) : data(static_cast<double>(v)) {}
    JsonValue(double v) : data(v) {}
    JsonValue(float v) : data(static_cast<double>(v)) {}
    JsonValue(std::string v) : data(std::move(v)) {}
    JsonValue(const char* v) : data(std::string(v ? v : "")) {}
    JsonValue(Array v) : data(std::move(v)) {}
    JsonValue(Object v) : data(std::move(v)) {}

    [[nodiscard]] bool is_null() const noexcept { return std::holds_alternative<std::nullptr_t>(data); }
    [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(data); }
    [[nodiscard]] bool is_number() const noexcept { return std::holds_alternative<double>(data); }
    [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<std::string>(data); }
    [[nodiscard]] bool is_array() const noexcept { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool is_object() const noexcept { return std::holds_alternative<Object>(data); }

    [[nodiscard]] bool as_bool(bool fallback = false) const noexcept {
        return is_bool() ? std::get<bool>(data) : fallback;
    }
    [[nodiscard]] double as_number(double fallback = 0.0) const noexcept {
        return is_number() ? std::get<double>(data) : fallback;
    }
    [[nodiscard]] std::int32_t as_int(std::int32_t fallback = 0) const noexcept {
        return is_number() ? static_cast<std::int32_t>(std::get<double>(data)) : fallback;
    }
    [[nodiscard]] const Object* as_object() const noexcept { return std::get_if<Object>(&data); }
    [[nodiscard]] Object* as_object() noexcept { return std::get_if<Object>(&data); }

    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept {
        const auto* obj = as_object();
        if (!obj) return nullptr;
        const auto it = obj->find(key);
        return (it != obj->end()) ? &it->second : nullptr;
    }

    [[nodiscard]] static JsonValue make_object() { return JsonValue(Object{}); }
    [[nodiscard]] static JsonValue make_array() { return JsonValue(Array{}); }

    [[nodiscard]] std::string dump() const;
};

[[nodiscard]] bool base64_decode(std::string_view encoded, std::string& decoded);
[[nodiscard]] std::string base64_encode(std::string_view raw);
[[nodiscard]] bool parse_json(std::string_view text, JsonValue& out);

// Decodes either Base64-encoded Primordial JSON or raw JSON text.
[[nodiscard]] bool decode_primordial_config(std::string_view raw_file, JsonValue& out_root);
[[nodiscard]] std::string encode_primordial_config(const JsonValue& root);

struct IndicatorConfigView {
    bool* enabled{nullptr};
    float* transparency{nullptr};
    bool* disable_header{nullptr};
    std::int32_t* pos_x{nullptr};
    std::int32_t* pos_y{nullptr};
    bool* pos_initialized{nullptr};
};

struct PrimordialConfigContext {
    MenuWindow* window{nullptr};
    std::span<MenuSubtab* const> legit_subtabs;
    std::array<IndicatorConfigView, 3> indicators{}; // 0=spectators, 1=keybinds, 2=exploits
    std::array<std::array<bool, 4>, 2>* info_logs{nullptr}; // [0=screen, 1=console][damage, hurt, purchase, aimbot]
    std::array<bool, 3>* mdl_team_enabled{nullptr};
    std::array<ModelChamsProfile, 18>* mdl_chams_profiles{nullptr};
    std::array<ModelGlowProfile, 3>* mdl_glow_profiles{nullptr};
    Combobox* mdl_type_local{nullptr};
    Combobox* mdl_type_enemy{nullptr};
    Combobox* mdl_type_friendly{nullptr};
    std::int32_t screen_w{1920};
    std::int32_t screen_h{1080};
    std::function<bool(std::size_t)> manage_allows;
};

// Applies a decoded Primordial JSON root to the live menu tree.
// Returns the number of widget values applied.
std::size_t apply_primordial_config(const JsonValue& root, const PrimordialConfigContext& ctx);

// Serializes the live menu tree into a Primordial JSON root (preserving existing sections
// when manage_allows(section) is false).
void serialize_primordial_config(JsonValue& root, const PrimordialConfigContext& ctx);

} // namespace primordial::ui
