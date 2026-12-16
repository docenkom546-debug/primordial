#include "primordial/visuals/visuals.hpp"
#include "primordial/animation/animation.hpp"
#include "primordial/core/types.hpp"
#include "primordial/engine/client_hooks.hpp"
#include "primordial/engine/exploits.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/engine/pattern_scan.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/misc/utility.hpp"
#include "primordial/movement/movement.hpp"
#include "primordial/rage/aimbot.hpp"
#include "primordial/rage/anti_aim.hpp"
#include "primordial/render/weapon_icons_rgba.hpp"
#include "primordial/resolver/resolver.hpp"
#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/ui/menu_window.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

namespace primordial::visuals {

namespace {

constexpr int kFrameNetUpdateEnd = 4;
constexpr int kFrameRenderStart = 5;
constexpr std::uint32_t kMatVarNoDraw = (1u << 2);
constexpr std::uint32_t kMatVarZNearer = (1u << 14);
constexpr std::uint32_t kMatVarIgnoreZ = (1u << 15);
constexpr std::uint32_t kMatVarWireframe = (1u << 28);
constexpr std::int32_t kBoneUsedByHitbox = 0x00000100;
constexpr float kDegToRad = 0.017453292519943295f;
constexpr float kPi = 3.14159265358979323846f;

struct ModelInfo {
    void* handle{};
    char name[260]{};
};

struct PlayerLagTracker {
    float prev_sim_time{0.0f};
    float max_sim_time{0.0f};
    float shift_until{-1.0f};
    core::Vec3 prev_origin{};
    bool breaking_lc{false};
    bool is_shifting{false};
    bool valid{false};
};

std::mutex g_lag_mtx;
std::array<PlayerLagTracker, 65> g_player_lag{};

// Verified against CS:GO 1.38.8.1 engine.dll CModelRender::DrawModelExecute (0x13E6A0):
// model = +0x20, flags = +0x30, entity_index = +0x34.
struct ModelRenderInfo {
    core::Vec3 origin{};
    core::Vec3 angles{};
    std::uint8_t pad_0x18[4]{};
    void* renderable{};
    const ModelInfo* model{};
    const void* model_to_world{};
    const void* lighting_offset{};
    const core::Vec3* lighting_origin{};
    std::int32_t flags{};
    std::int32_t entity_index{};
};
static_assert(offsetof(ModelRenderInfo, model) == 0x20, "ModelRenderInfo::model offset mismatch");
static_assert(offsetof(ModelRenderInfo, flags) == 0x30, "ModelRenderInfo::flags offset mismatch");
static_assert(offsetof(ModelRenderInfo, entity_index) == 0x34,
              "ModelRenderInfo::entity_index offset mismatch");

struct StudioBone {
    std::int32_t name_index{};
    std::int32_t parent{};
    std::uint8_t pad0[0x9C]{};
    std::int32_t flags{};
    std::uint8_t pad1[0x30]{};
};
static_assert(sizeof(StudioBone) == 0xD8, "StudioBone size mismatch");

struct StudioBbox {
    std::int32_t bone{};
    std::int32_t group{};
    core::Vec3 bbmin{};
    core::Vec3 bbmax{};
    std::int32_t hitbox_name_index{};
    std::int32_t pad0[3]{};
    float radius{};
    std::int32_t pad1[4]{};
};
static_assert(sizeof(StudioBbox) == 0x44, "StudioBbox size mismatch");

struct StudioHitboxSet {
    std::int32_t name_index{};
    std::int32_t num_hitboxes{};
    std::int32_t hitbox_index{};

    [[nodiscard]] const StudioBbox* hitbox(std::int32_t i) const noexcept {
        if (i < 0 || i >= num_hitboxes) {
            return nullptr;
        }
        return reinterpret_cast<const StudioBbox*>(
                   reinterpret_cast<const std::uint8_t*>(this) + hitbox_index) +
               i;
    }
};
static_assert(sizeof(StudioHitboxSet) == 0x0C, "StudioHitboxSet size mismatch");

struct StudioHdr {
    std::uint8_t pad0[0x9C]{};
    std::int32_t num_bones{};
    std::int32_t bone_index{};
    std::uint8_t pad1[0x08]{};
    std::int32_t num_hitbox_sets{};
    std::int32_t hitbox_set_index{};

    [[nodiscard]] const StudioBone* bone(std::int32_t i) const noexcept {
        if (i < 0 || i >= num_bones) {
            return nullptr;
        }
        return reinterpret_cast<const StudioBone*>(
                   reinterpret_cast<const std::uint8_t*>(this) + bone_index) +
               i;
    }

    // Verified against primordial.bin sub_401FF4B0 (+0xAC num_hitbox_sets, +0xB0 hitbox_set_index).
    [[nodiscard]] const StudioHitboxSet* hitbox_set(std::int32_t i) const noexcept {
        if (i < 0 || i >= num_hitbox_sets) {
            return nullptr;
        }
        return reinterpret_cast<const StudioHitboxSet*>(
                   reinterpret_cast<const std::uint8_t*>(this) + hitbox_set_index) +
               i;
    }
};
static_assert(offsetof(StudioHdr, num_hitbox_sets) == 0xAC, "StudioHdr::num_hitbox_sets mismatch");
static_assert(offsetof(StudioHdr, hitbox_set_index) == 0xB0, "StudioHdr::hitbox_set_index mismatch");

struct ViewSetup {
    std::uint8_t pad0[0xB0]{};
    float fov{};
    float fov_viewmodel{};
    core::Vec3 origin{};
    core::Vec3 angles{};
    float z_near{};
};
static_assert(offsetof(ViewSetup, z_near) == 0xD0, "ViewSetup::z_near must be at +0xD0");

struct BulletTracerEntry {
    core::Vec3 start{};
    core::Vec3 end{};
    render::Color4u8 color{};
    float width{2.0f};
    double created_sec{};
    double duration_sec{2.0};
};

struct ImpactEntry {
    core::Vec3 pos{};
    render::Color4u8 color{};
    double created_sec{};
};

struct DamageEntry {
    core::Vec3 pos{};
    std::int32_t damage{};
    render::Color4u8 color{};
    double created_sec{};
};

struct HitmarkerState {
    double last_hit_sec{-10.0};
    core::Vec3 world_pos{};
    render::Color4u8 color{220, 220, 220, 255};
};

void* g_cvar = nullptr;
void* g_material_system = nullptr;
void* g_render_view = nullptr;
void* g_model_info = nullptr;
void* g_surface = nullptr;
void* g_cinput = nullptr;

// Verified against CS:GO 1.38.8.1 client.dll (0x2C8F66) and primordial.bin sub_401FA7E0.
struct GlowObjectDefinition {
    std::int32_t next_free_slot{};
    void* entity{};
    float r{};
    float g{};
    float b{};
    float a{};
    std::uint8_t pad_0x18[0x10]{};
    bool render_when_occluded{};
    bool render_when_unoccluded{};
    bool full_bloom_render{};
    std::uint8_t pad_0x2B[5]{};
    std::int32_t glow_style{};
    std::uint8_t pad_0x34[4]{};
};
static_assert(sizeof(GlowObjectDefinition) == 0x38, "GlowObjectDefinition size mismatch");
static_assert(offsetof(GlowObjectDefinition, entity) == 0x04, "GlowObjectDefinition::entity");
static_assert(offsetof(GlowObjectDefinition, r) == 0x08, "GlowObjectDefinition::r");
static_assert(offsetof(GlowObjectDefinition, render_when_occluded) == 0x28,
              "GlowObjectDefinition::render_when_occluded");
static_assert(offsetof(GlowObjectDefinition, glow_style) == 0x30,
              "GlowObjectDefinition::glow_style");

struct GlowObjectManager {
    GlowObjectDefinition* defs{};
    std::int32_t alloc_count{};
    std::int32_t grow_size{};
    std::int32_t size{};
};

GlowObjectManager* g_glow_manager = nullptr;
void* g_engine_trace = nullptr;
void* g_view_render_beams = nullptr;
void* g_debug_overlay = nullptr;
std::int32_t g_last_client_impact_count = 0;
void* g_last_client_impact_player = nullptr;
using LoadNamedSkyFn = void(__fastcall*)(const char* sky_name);
LoadNamedSkyFn g_load_named_sky = nullptr;
std::string g_default_sky_name;
bool g_sky_overridden = false;

struct TonemapBackup {
    void* entity{nullptr};
    std::int32_t ent_idx{-1};
    bool has_backup{false};
    std::uint8_t use_min{0};
    std::uint8_t use_max{0};
    std::uint8_t use_bloom{0};
    float min_exp{0.0f};
    float max_exp{0.0f};
    float bloom_scale{0.0f};
    float bloom_scale_min{0.0f};
};
TonemapBackup g_tonemap_backup{};
bool g_tonemap_bloom_active = false;
bool g_tonemap_exp_active = false;

// Custom .wav hitsounds scanned from primordial/hitsounds/ (sub_4020D0B0).
std::vector<std::string> g_custom_hitsounds;

struct CrosshairGameCache {
    float spread_cone{0.0f};
    bool has_spread{false};
    bool has_wall{false};
    bool can_penetrate{false};
};
std::mutex g_crosshair_mtx;
CrosshairGameCache g_crosshair_cache{};

struct GrenadeWarningEntry {
    std::int16_t weapon_id{0};
    bool is_friendly{false};
    std::vector<core::Vec3> points;
    core::Vec3 end_pos{};
};
std::vector<GrenadeWarningEntry> g_grenade_warnings;
std::array<std::atomic<bool>, 65> g_player_visible{};
std::atomic<bool> g_esp_anim_dirty{false};
std::atomic<bool> g_reset_world_caches{false};
std::atomic<bool> g_in_post_screen_effects{false};
std::atomic<BacktrackQueryFn> g_backtrack_query{nullptr};

struct ParticleBurstEntry {
    core::Vec3 origin{};
    render::Color4u8 color{};
    double created_sec{0.0};
};
struct HitModelRecord {
    std::int32_t entity_index{0};
    double time_sec{0.0};
    animation::BoneMatrixArray bones{};
};
std::vector<ParticleBurstEntry> g_particle_bursts;
std::deque<HitModelRecord> g_hit_models;
std::mutex g_wav_mtx;
std::vector<std::uint8_t> g_scaled_wav_buf;

// Verified against primordial.bin sub_40202240 and CS:GO 1.38.8.1 client.dll CViewRenderBeams[12] (0x103901B0).
struct BeamInfo {
    std::int32_t type{0};
    void* start_ent{nullptr};
    std::int32_t start_attachment{0};
    void* end_ent{nullptr};
    std::int32_t end_attachment{0};
    core::Vec3 start{};
    core::Vec3 end{};
    std::int32_t model_index{-1};
    const char* model_name{nullptr};
    std::int32_t halo_index{0};
    const char* halo_name{nullptr};
    float halo_scale{0.0f};
    float life{0.0f};
    float width{0.0f};
    float end_width{0.0f};
    float fade_length{0.0f};
    float amplitude{0.0f};
    float brightness{0.0f};
    float speed{0.0f};
    std::int32_t start_frame{0};
    float frame_rate{0.0f};
    float red{0.0f};
    float green{0.0f};
    float blue{0.0f};
    bool renderable{true};
    std::uint8_t pad_0x71[3]{};
    std::int32_t segments{2};
    std::int32_t flags{0};
    core::Vec3 center{};
    float start_radius{0.0f};
    float end_radius{0.0f};
};
static_assert(sizeof(BeamInfo) == 0x90, "BeamInfo size mismatch");
static_assert(offsetof(BeamInfo, start) == 0x14, "BeamInfo::start mismatch");
static_assert(offsetof(BeamInfo, end) == 0x20, "BeamInfo::end mismatch");
static_assert(offsetof(BeamInfo, model_name) == 0x30, "BeamInfo::model_name mismatch");
static_assert(offsetof(BeamInfo, life) == 0x40, "BeamInfo::life mismatch");
static_assert(offsetof(BeamInfo, flags) == 0x78, "BeamInfo::flags mismatch");

// Verified against primordial.bin sub_40205E00 and CS:GO 1.38.8.1 engine.dll CEngineTraceClient[5] (0x1020DEA0).
struct alignas(16) VecAligned {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float w{0.0f};
};

struct alignas(16) TraceRayDesc {
    VecAligned start{};
    VecAligned delta{};
    VecAligned start_offset{};
    VecAligned extents{};
    const void* world_axis_transform{nullptr};
    bool is_ray{true};
    bool is_swept{false};
    std::uint8_t pad[10]{};

    void init_hull(const core::Vec3& s, const core::Vec3& e, const core::Vec3& mins,
                   const core::Vec3& maxs) noexcept {
        delta = {e.x - s.x, e.y - s.y, e.z - s.z, 0.0f};
        world_axis_transform = nullptr;
        is_swept = (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z) != 0.0f;
        extents = {(maxs.x - mins.x) * 0.5f, (maxs.y - mins.y) * 0.5f, (maxs.z - mins.z) * 0.5f, 0.0f};
        is_ray = (extents.x * extents.x + extents.y * extents.y + extents.z * extents.z) < 1e-6f;
        start_offset = {(mins.x + maxs.x) * 0.5f, (mins.y + maxs.y) * 0.5f, (mins.z + maxs.z) * 0.5f, 0.0f};
        start = {s.x + start_offset.x, s.y + start_offset.y, s.z + start_offset.z, 0.0f};
        start_offset.x = -start_offset.x;
        start_offset.y = -start_offset.y;
        start_offset.z = -start_offset.z;
    }
};
static_assert(sizeof(TraceRayDesc) == 0x50, "TraceRayDesc size mismatch");

struct TracePlane {
    core::Vec3 normal{};
    float dist{0.0f};
    std::uint8_t type{0};
    std::uint8_t signbits{0};
    std::uint8_t pad[2]{};
};

struct TraceSurface {
    const char* name{nullptr};
    std::int16_t surface_props{0};
    std::uint16_t flags{0};
};

struct GameTrace {
    core::Vec3 startpos{};
    core::Vec3 endpos{};
    TracePlane plane{};
    float fraction{1.0f};
    std::int32_t contents{0};
    std::uint16_t disp_flags{0};
    bool allsolid{false};
    bool startsolid{false};
    float fraction_left_solid{0.0f};
    TraceSurface surface{};
    std::int32_t hitgroup{0};
    std::int16_t physicsbone{0};
    std::uint16_t world_surface_index{0};
    void* entity{nullptr};
    std::int32_t hitbox{0};
};
static_assert(sizeof(GameTrace) == 0x54, "GameTrace size mismatch");
static_assert(offsetof(GameTrace, fraction) == 0x2C, "GameTrace::fraction mismatch");

class ITraceFilter {
public:
    virtual bool should_hit_entity(void* entity, std::int32_t contents_mask) = 0;
    virtual std::int32_t get_trace_type() const = 0;
};

class TraceFilterSkipEntity final : public ITraceFilter {
public:
    explicit TraceFilterSkipEntity(void* skip) noexcept : skip_(skip) {}
    bool should_hit_entity(void* entity, std::int32_t /*contents_mask*/) override {
        return entity != skip_;
    }
    std::int32_t get_trace_type() const override { return 0; } // TRACE_EVERYTHING
private:
    void* skip_{nullptr};
};

class ThirdpersonTraceFilter final : public ITraceFilter {
public:
    explicit ThirdpersonTraceFilter(void* skip, void* skip_weapon,
                                    std::int32_t max_clients) noexcept
        : skip_(skip), skip_weapon_(skip_weapon), max_clients_(max_clients) {}
    bool should_hit_entity(void* entity, std::int32_t /*contents_mask*/) override {
        if (!entity || entity == skip_ || entity == skip_weapon_) {
            return false;
        }
        const std::int32_t idx = sdk::PlayerEntity(entity).entindex();
        return idx < 1 || idx > max_clients_;
    }
    std::int32_t get_trace_type() const override { return 0; } // TRACE_EVERYTHING
private:
    void* skip_{nullptr};
    void* skip_weapon_{nullptr};
    std::int32_t max_clients_{64};
};

struct GrenadePredCache {
    bool valid{false};
    std::int16_t weapon_id{0};
    std::vector<core::Vec3> points;
    std::vector<core::Vec3> bounces;
    core::Vec3 end_pos{};
};
std::mutex g_grenade_mtx;
GrenadePredCache g_grenade_cache{};

bool spawn_primordial_beam(const core::Vec3& start, const core::Vec3& end, render::Color4u8 col,
                           float width, float duration) noexcept {
    if (!g_view_render_beams) {
        return false;
    }
    void** vtable = *reinterpret_cast<void***>(g_view_render_beams);
    if (!vtable || !vtable[12]) {
        return false;
    }
    using CreateBeamPointsFn = void*(__thiscall*)(void*, BeamInfo&);
    using DrawBeamFn = void(__thiscall*)(void*, void*);

    static constexpr const char* kBeamSprites[] = {
        "sprites/laserbeam.vmt",
        "sprites/physbeam.vmt",
        "sprites/purplelaser1.vmt",
    };

    for (const char* sprite : kBeamSprites) {
        BeamInfo info{};
        info.type = 0; // TE_BEAMPOINTS
        info.start = start;
        info.end = end;
        info.model_index = -1;
        info.model_name = sprite;
        info.life = std::max(0.1f, duration);
        info.width = width;
        info.end_width = width;
        info.fade_length = 1.0f;
        info.amplitude = 0.0f;
        info.brightness = static_cast<float>(col.a);
        info.speed = 0.0f;
        info.start_frame = 0;
        info.frame_rate = 0.0f;
        info.red = static_cast<float>(col.r);
        info.green = static_cast<float>(col.g);
        info.blue = static_cast<float>(col.b);
        info.renderable = true;
        info.segments = 2;
        info.flags = 0x8308; // primordial.bin sub_40202240 verbatim flags

        if (void* beam = reinterpret_cast<CreateBeamPointsFn>(vtable[12])(g_view_render_beams, info)) {
            if (vtable[4]) {
                reinterpret_cast<DrawBeamFn>(vtable[4])(g_view_render_beams, beam);
            }
            return true;
        }
    }
    return false;
}

// Verified against CS:GO 1.38.8.1 client.dll (0x1042F1AA..0x1042F24C, VDebugOverlay004[1]).
void add_box_overlay(const core::Vec3& origin, float half_extent, render::Color4u8 col,
                     float duration) noexcept {
    if (!g_debug_overlay || !std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(origin.z)) {
        return;
    }
    void** vtable = *reinterpret_cast<void***>(g_debug_overlay);
    if (!vtable || !vtable[1]) {
        return;
    }
    const core::Vec3 mins{-half_extent, -half_extent, -half_extent};
    const core::Vec3 maxs{half_extent, half_extent, half_extent};
    const core::Vec3 orient{0.0f, 0.0f, 0.0f};
    const int alpha = (col.a == 255) ? 127 : static_cast<int>(col.a);
    using AddBoxOverlayFn =
        void(__thiscall*)(void*, const core::Vec3&, const core::Vec3&, const core::Vec3&,
                          const core::Vec3&, int, int, int, int, float);
    reinterpret_cast<AddBoxOverlayFn>(vtable[1])(
        g_debug_overlay, origin, mins, maxs, orient, static_cast<int>(col.r),
        static_cast<int>(col.g), static_cast<int>(col.b), alpha, duration);
}

class IGameEventListener2 {
public:
    virtual ~IGameEventListener2() = default;
    virtual void fire_game_event(void* game_event) = 0;
    virtual int get_event_debug_id() { return 42; }
};

void handle_game_event(void* game_event) noexcept;

class VisualsEventListener final : public IGameEventListener2 {
public:
    void fire_game_event(void* game_event) override { handle_game_event(game_event); }
};

void* g_event_manager = nullptr;
VisualsEventListener g_event_listener{};
const engine::ClientClass* g_precip_class = nullptr;
void* g_precip_networkable = nullptr;
void* g_precip_entity = nullptr;
int g_precip_slot = -1;
std::int32_t g_precip_native_type = -1;
std::int32_t g_precip_off_type = 0;
float g_precip_last_dens = -1.0f;
float g_precip_target_density = 0.0f;
std::size_t g_precip_last_wtype = 0;

void cvar_set_float(const char* name, float value) noexcept;
void cvar_set_int(const char* name, std::int32_t value) noexcept;

void restore_weather_cvars() noexcept {
    cvar_set_float("r_RainRadius", 1500.0f);
    cvar_set_float("r_raindensity", 0.001f);
    cvar_set_float("r_rainspeed", 600.0f);
    cvar_set_float("r_rainalpha", 0.4f);
    cvar_set_float("r_rainlength", 0.1f);
    cvar_set_float("r_rainwidth", 0.5f);
}

void destroy_weather_entity(bool release_engine_obj, bool reset_cvars = false) noexcept {
    if (release_engine_obj && g_precip_networkable && g_precip_entity && g_precip_slot >= 0 &&
        engine::get_engine().get_client_entity(g_precip_slot) == g_precip_entity) {
        void** vt = *reinterpret_cast<void***>(g_precip_networkable);
        if (vt && vt[1]) {
            using ReleaseFn = void(__thiscall*)(void*);
            reinterpret_cast<ReleaseFn>(vt[1])(g_precip_networkable);
        }
    }
    if (reset_cvars && g_precip_last_wtype != 0) {
        restore_weather_cvars();
    }
    g_precip_networkable = nullptr;
    g_precip_entity = nullptr;
    g_precip_slot = -1;
    g_precip_native_type = -1;
    g_precip_off_type = 0;
    g_precip_last_dens = -1.0f;
    g_precip_target_density = 0.0f;
    g_precip_last_wtype = 0;
}

// Maps menu Weather selection (1=Rain, 2=Rainstorm, 3=Snow, 4=Ash) to safe CClient_Precipitation types:
// 0 = legacy rain ("particle/rain"), 1 = legacy snow ("particle/snow").
// Types 2/3 require BSP brushes and types 4..7 can dereference null CParticleCollection* in client.dll.
std::int32_t map_weather_precip_type(std::size_t weather_type) noexcept {
    return (weather_type == 3 || weather_type == 4) ? 1 : 0;
}

float apply_weather_cvars(std::size_t weather_type, float dens) noexcept {
    cvar_set_int("r_DrawRain", 1);
    cvar_set_int("r_RainSimulate", 1);
    // Keep emission box tighter than CS:GO's 1500 default so particle rate scales cleanly without
    // overflowing CMeshBuilder's 32768-index limit (5461 quads) during slower precipitation.
    cvar_set_float("r_RainRadius", 1000.0f);

    float alpha = 0.5f;
    float cvar_density = 0.001f;
    float precip_density = 0.4f;
    float speed = 600.0f;
    float length = 0.12f;
    float width = 0.5f;

    switch (weather_type) {
    case 1: // Rain
        alpha = std::clamp(0.35f + dens * 0.55f, 0.2f, 1.0f);
        precip_density = std::clamp(0.25f + dens * 1.15f, 0.25f, 1.40f);
        cvar_density = std::clamp(0.001f + dens * 0.015f, 0.001f, 0.02f);
        speed = 600.0f;
        length = 0.12f;
        width = 0.5f;
        break;
    case 2: // Rainstorm
        alpha = std::clamp(0.55f + dens * 0.45f, 0.4f, 1.0f);
        precip_density = std::clamp(0.50f + dens * 1.50f, 0.50f, 2.00f);
        cvar_density = std::clamp(0.003f + dens * 0.025f, 0.003f, 0.03f);
        speed = 950.0f;
        length = 0.18f;
        width = 0.75f;
        break;
    case 3: // Snow
        alpha = std::clamp(0.45f + dens * 0.55f, 0.3f, 1.0f);
        // SimulateSnow has no built-in max lifetime and slow fall speed, so keep m_flDensity moderate.
        precip_density = std::clamp(0.08f + dens * 0.37f, 0.08f, 0.45f);
        cvar_density = std::clamp(0.001f + dens * 0.008f, 0.001f, 0.01f);
        speed = 135.0f;
        length = 0.04f;
        width = 1.25f;
        break;
    case 4: // Ash
        alpha = std::clamp(0.3f + dens * 0.45f, 0.2f, 0.85f);
        precip_density = std::clamp(0.06f + dens * 0.30f, 0.06f, 0.36f);
        cvar_density = std::clamp(0.001f + dens * 0.006f, 0.001f, 0.008f);
        speed = 70.0f;
        length = 0.03f;
        width = 0.85f;
        break;
    default:
        return 0.0f;
    }

    cvar_set_float("r_rainalpha", alpha);
    cvar_set_float("r_raindensity", cvar_density);
    cvar_set_float("r_rainspeed", speed);
    cvar_set_float("r_rainlength", length);
    cvar_set_float("r_rainwidth", width);
    return precip_density;
}

// CS:GO CClient_Precipitation::Render() draws all active m_Particles in one MATERIAL_QUADS
// batch (6 indices per particle; DX9 dynamic index buffer cap is 32768 -> 5461 particles).
// SimulateSnow also lacks a lifetime check, so expire aged particles and cap active count.
void prune_weather_particles(void* ent_raw, std::int32_t off_type,
                             std::int32_t precip_type, float target_density) noexcept {
    if (!ent_raw || off_type <= 0) {
        return;
    }
    constexpr std::uint16_t kInvalidIdx = 0xFFFFu;
    constexpr std::size_t kParticleStride = 48; // sizeof(CPrecipitationParticle) in client.dll
    constexpr std::uint16_t kPauseEmitCount = 3200u;
    constexpr std::uint16_t kHardMaxParticles = 4096u;
    constexpr float kSnowMaxLifetimeSec = 6.0f;

    auto* base = reinterpret_cast<std::uint8_t*>(ent_raw);
    auto* density_ptr = reinterpret_cast<float*>(base + off_type + 8); // m_flDensity (+0xA08)
    auto* list_base = base + off_type + 12;                            // m_Particles (+0xA0C)

    auto* mem = *reinterpret_cast<std::uint8_t**>(list_base);
    const std::int32_t alloc_count = *reinterpret_cast<const std::int32_t*>(list_base + 4);
    auto* head = reinterpret_cast<std::uint16_t*>(list_base + 12);       // +0xA18
    auto* tail = reinterpret_cast<std::uint16_t*>(list_base + 14);       // +0xA1A
    auto* first_free = reinterpret_cast<std::uint16_t*>(list_base + 16); // +0xA1C
    auto* elem_count = reinterpret_cast<std::uint16_t*>(list_base + 18); // +0xA1E
    const std::uint16_t last_alloc = *reinterpret_cast<const std::uint16_t*>(list_base + 22);

    if (!mem || alloc_count <= 0 || alloc_count > 65535) {
        *density_ptr = target_density;
        return;
    }

    auto valid_idx = [&](std::uint16_t idx) noexcept {
        return idx != kInvalidIdx && static_cast<std::int32_t>(idx) < alloc_count && idx <= last_alloc;
    };

    auto free_particle = [&](std::uint16_t idx) noexcept {
        if (!valid_idx(idx)) {
            return false;
        }
        std::uint8_t* node = mem + kParticleStride * idx;
        auto* prev = reinterpret_cast<std::uint16_t*>(node + 44);
        auto* next = reinterpret_cast<std::uint16_t*>(node + 46);
        const std::uint16_t p = *prev;
        const std::uint16_t n = *next;
        if (p == idx || (p != kInvalidIdx && !valid_idx(p)) || (n != kInvalidIdx && !valid_idx(n))) {
            return false;
        }
        if (p == kInvalidIdx) {
            *head = n;
        } else {
            *reinterpret_cast<std::uint16_t*>(mem + kParticleStride * p + 46) = n;
        }
        if (n == kInvalidIdx) {
            *tail = p;
        } else {
            *reinterpret_cast<std::uint16_t*>(mem + kParticleStride * n + 44) = p;
        }
        *prev = idx;
        *next = *first_free;
        *first_free = idx;
        if (*elem_count > 0) {
            --(*elem_count);
        }
        return true;
    };

    const auto* globals = engine::get_prediction().globals();
    if (precip_type == 1 && globals) {
        const float curtime = globals->cur_time;
        std::uint16_t idx = *head;
        for (std::int32_t steps = 0; valid_idx(idx) && steps < alloc_count; ++steps) {
            const std::uint8_t* node = mem + kParticleStride * idx;
            const std::uint16_t next_idx = *reinterpret_cast<const std::uint16_t*>(node + 46);
            const float created_at = *reinterpret_cast<const float*>(node + 24);
            const float age = curtime - created_at;
            if (!std::isfinite(created_at) || age > kSnowMaxLifetimeSec || age < -1.0f) {
                if (!free_particle(idx)) {
                    break;
                }
            }
            idx = next_idx;
        }
    }

    for (std::int32_t steps = 0; *elem_count > kHardMaxParticles && valid_idx(*head) && steps < alloc_count; ++steps) {
        if (!free_particle(*head)) {
            break;
        }
    }

    *density_ptr = (*elem_count >= kPauseEmitCount) ? 0.0f : target_density;
}

// Real CS:GO 3D world weather via CClient_Precipitation client entity.
void update_weather_entity() noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    const std::size_t weather_type = ui::cfg_index("k438", 0);

    if (!eng.is_in_game() || eng.get_client_entity(eng.get_local_player()) == nullptr) {
        if (g_precip_networkable) {
            destroy_weather_entity(false, true);
        }
        return;
    }

    if (weather_type == 0) {
        if (g_precip_networkable) {
            destroy_weather_entity(true, true);
        }
        return;
    }

    const std::int32_t target_precip_type = map_weather_precip_type(weather_type);
    const bool entity_still_live =
        (g_precip_networkable && g_precip_entity && g_precip_slot >= 0 &&
         eng.get_client_entity(g_precip_slot) == g_precip_entity);

    // Recreate if the engine freed our slot on map change or if base material type (rain<->snow) changed.
    if (g_precip_networkable &&
        (!entity_still_live || g_precip_native_type != target_precip_type)) {
        destroy_weather_entity(entity_still_live, false);
    }

    const float dens = std::clamp(ui::cfg_float("k439", 50.0f) / 100.0f, 0.05f, 1.0f);
    if (std::fabs(dens - g_precip_last_dens) > 0.01f || weather_type != g_precip_last_wtype) {
        g_precip_target_density = apply_weather_cvars(weather_type, dens);
        g_precip_last_dens = dens;
        g_precip_last_wtype = weather_type;
    }

    if (!g_precip_networkable && g_precip_class && g_precip_class->create_fn) {
        int free_slot = -1;
        for (int slot = 2047; slot >= 2000; --slot) {
            if (eng.get_client_entity(slot) == nullptr) {
                free_slot = slot;
                break;
            }
        }
        if (free_slot < 0) {
            return;
        }

        using CreateFn = void*(__cdecl*)(int, int);
        void* net = reinterpret_cast<CreateFn>(g_precip_class->create_fn)(free_slot, 0);
        if (!net) {
            return;
        }

        void* ent_raw = eng.get_client_entity(free_slot);
        if (!ent_raw) {
            ent_raw = reinterpret_cast<std::uint8_t*>(net) - 8;
        }
        void** nvt = *reinterpret_cast<void***>(net);
        const std::int32_t off_type = netvars.get_offset(
            engine::fnv1a_str("DT_Precipitation"), engine::fnv1a_str("m_nPrecipType"));
        if (!nvt || !nvt[1] || !nvt[4] || !nvt[5] || !nvt[6] || !nvt[7] || off_type <= 0) {
            if (nvt && nvt[1]) {
                using ReleaseFn = void(__thiscall*)(void*);
                reinterpret_cast<ReleaseFn>(nvt[1])(net);
            }
            return;
        }

        using DataFn = void(__thiscall*)(void*, int);
        // Standard Source IClientNetworkable lifecycle:
        // OnPreDataChanged -> PreDataUpdate -> mutate netvars -> PostDataUpdate -> OnDataChanged
        reinterpret_cast<DataFn>(nvt[4])(net, 0); // OnPreDataChanged(DATA_UPDATE_CREATED)
        reinterpret_cast<DataFn>(nvt[6])(net, 0); // PreDataUpdate(DATA_UPDATE_CREATED)

        *reinterpret_cast<std::int32_t*>(reinterpret_cast<std::uint8_t*>(ent_raw) + off_type) =
            target_precip_type;

        const std::int32_t off_col = netvars.get_offset(
            engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_Collision"));
        std::int32_t off_mins = netvars.get_offset(
            engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_vecMins"));
        std::int32_t off_maxs = netvars.get_offset(
            engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_vecMaxs"));
        if (off_mins <= 0 && off_col > 0) {
            const std::int32_t sub_mins = netvars.get_offset(
                engine::fnv1a_str("DT_CollisionProperty"), engine::fnv1a_str("m_vecMins"));
            if (sub_mins >= 8) {
                off_mins = off_col + sub_mins;
            }
        }
        if (off_maxs <= 0 && off_col > 0) {
            const std::int32_t sub_maxs = netvars.get_offset(
                engine::fnv1a_str("DT_CollisionProperty"), engine::fnv1a_str("m_vecMaxs"));
            if (sub_maxs >= 8) {
                off_maxs = off_col + sub_maxs;
            }
        }
        if (off_mins > 0 && off_maxs > off_mins && (off_col <= 0 || off_mins >= off_col + 8)) {
            *reinterpret_cast<core::Vec3*>(reinterpret_cast<std::uint8_t*>(ent_raw) + off_mins) = {
                -32768.0f, -32768.0f, -32768.0f};
            *reinterpret_cast<core::Vec3*>(reinterpret_cast<std::uint8_t*>(ent_raw) + off_maxs) = {
                32768.0f, 32768.0f, 32768.0f};
        }

        reinterpret_cast<DataFn>(nvt[7])(net, 0); // PostDataUpdate(DATA_UPDATE_CREATED)
        reinterpret_cast<DataFn>(nvt[5])(net, 0); // OnDataChanged(DATA_UPDATE_CREATED)

        // Override OnDataChanged's default m_flDensity (2.55) before initial Think/Render so the
        // first burst stays safely below the DX9 index buffer limit.
        *reinterpret_cast<float*>(reinterpret_cast<std::uint8_t*>(ent_raw) + off_type + 8) =
            g_precip_target_density;

        // RenderView loops g_Precipitations right after FrameStageNotify(FRAME_RENDER_START) and
        // calls IMatRenderContext::Bind(m_pMat, 0) without a null check. Run Precache() + ClientThink()
        // immediately so m_pMat (+0x9D8) and initial bounds/drops exist before the first render pass.
        void** ent_vt = *reinterpret_cast<void***>(ent_raw);
        if (ent_vt && ent_vt[34]) {
            using PrecacheFn = void(__thiscall*)(void*);
            reinterpret_cast<PrecacheFn>(ent_vt[34])(ent_raw);
        }
        void* thinkable = reinterpret_cast<std::uint8_t*>(ent_raw) + 12;
        void** think_vt = *reinterpret_cast<void***>(thinkable);
        if (think_vt && think_vt[1]) {
            using ClientThinkFn = void(__thiscall*)(void*);
            reinterpret_cast<ClientThinkFn>(think_vt[1])(thinkable);
        }

        g_precip_networkable = net;
        g_precip_entity = ent_raw;
        g_precip_slot = free_slot;
        g_precip_native_type = target_precip_type;
        g_precip_off_type = off_type;
    }

    if (g_precip_entity && g_precip_off_type > 0) {
        prune_weather_particles(g_precip_entity, g_precip_off_type, target_precip_type,
                                g_precip_target_density);
    }
}

using KeyValuesCtorFn = void(__thiscall*)(void* kv, const char* name, void* a2, void* a3);
using KeyValuesLoadFromBufferFn = bool(__thiscall*)(void* kv, const char* resource_name,
                                                    const char* buf, void* file_sys,
                                                    const char* path_id, void* eval_sym,
                                                    void* unk);
KeyValuesCtorFn g_kv_ctor = nullptr;
KeyValuesLoadFromBufferFn g_kv_load_from_buffer = nullptr;

// Exact 8 material slots from primordial.bin sub_401F9990 / sub_401F8280.
struct PrimordialMaterials {
    bool initialized{false};
    void* textured_full{nullptr};   // [14351] VMT 0x4065C350
    void* textured_simple{nullptr}; // [14352] VMT 0x4065C5E8
    void* flat{nullptr};            // [14353] debug/debugdrawflat
    void* contour_glow{nullptr};    // [14354] VMT 0x4065C750 (Contour & Glow Overlay)
    void* glass{nullptr};           // [14355] cologne_prediction_glass
    void* bubble{nullptr};          // [14356] crystal_clear
    void* chrome{nullptr};          // [14357] models/gibs/glass/glass
    void* cloak{nullptr};           // [14358] VMT 0x4065C828 (Swish)
};
PrimordialMaterials g_chams_mats{};

// Animated HP tracking per player index (1..64) matching primordial.bin sub_401FF4E0.
struct EspAnimState {
    float display_hp{100.0f};
    double last_update_sec{0.0};
};
std::array<EspAnimState, 65> g_esp_anim{};

core::Vec3 g_saved_aim_punch{};
core::Vec3 g_saved_view_punch{};
bool g_recoil_suppressed = false;

std::mutex g_events_mtx;
std::vector<BulletTracerEntry> g_tracers;
std::vector<ImpactEntry> g_impacts;
std::vector<DamageEntry> g_damages;
HitmarkerState g_hitmarker{};

std::mutex g_w2s_mtx;
std::array<float, 16> g_cached_w2s{};
bool g_has_cached_w2s = false;

struct EspPlayerSnapshot {
    bool valid{false};
    bool has_skeleton{false};
    core::Vec3 origin{};
    core::Vec3 mins{-16.0f, -16.0f, 0.0f};
    core::Vec3 maxs{16.0f, 16.0f, 72.0f};
    core::Vec3 view_offset{0.0f, 0.0f, 64.0f};
    core::Vec3 eye_angles{};
    std::array<core::Vec3, 5> spine{};
    std::array<core::Vec3, 7> arms{};
    std::array<core::Vec3, 7> legs{};
};

struct EspSceneSnapshot {
    bool valid{false};
    core::Vec3 local_origin{};
    core::Vec3 view_angles{};
    std::array<EspPlayerSnapshot, 65> players{};
};

EspSceneSnapshot g_esp_snapshot{};
EspSceneSnapshot g_esp_build_snap{};
EspSceneSnapshot g_esp_render_snap{};

[[nodiscard]] double now_sec() noexcept {
    using clock = std::chrono::steady_clock;
    static const auto t0 = clock::now();
    return std::chrono::duration<double>(clock::now() - t0).count();
}

template <typename Fn>
[[nodiscard]] Fn get_vfunc(void* instance, std::size_t index) noexcept {
    void** vtable = *reinterpret_cast<void***>(instance);
    return reinterpret_cast<Fn>(vtable[index]);
}

[[nodiscard]] void* find_cvar(const char* name) noexcept {
    if (!g_cvar || !name) {
        return nullptr;
    }
    using Fn = void*(__thiscall*)(void*, const char*);
    return get_vfunc<Fn>(g_cvar, 16)(g_cvar, name);
}

[[nodiscard]] std::uint8_t* convar_root(void* cv) noexcept {
    if (!cv) {
        return nullptr;
    }
    auto* cur = reinterpret_cast<std::uint8_t*>(cv);
    for (int depth = 0; depth < 8; ++depth) {
        auto* parent = *reinterpret_cast<std::uint8_t* const*>(cur + 0x1C);
        if (!parent || parent == cur) {
            break;
        }
        cur = parent;
    }
    return cur;
}

void cvar_set_float(const char* name, float value) noexcept {
    void* cv = convar_root(find_cvar(name));
    if (!cv) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float);
    get_vfunc<Fn>(cv, 15)(cv, value);
}

void cvar_set_int(const char* name, std::int32_t value) noexcept {
    void* cv = convar_root(find_cvar(name));
    if (!cv) {
        return;
    }
    using Fn = void(__thiscall*)(void*, std::int32_t);
    get_vfunc<Fn>(cv, 16)(cv, value);
}

void cvar_set_string(const char* name, const char* value) noexcept {
    void* cv = convar_root(find_cvar(name));
    if (!cv || !value) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const char*);
    get_vfunc<Fn>(cv, 14)(cv, value);
}

[[nodiscard]] const char* cvar_get_string(const char* name) noexcept {
    const auto* root = convar_root(find_cvar(name));
    if (!root) {
        return nullptr;
    }
    return *reinterpret_cast<const char* const*>(root + 0x24);
}

[[nodiscard]] float cvar_get_float(const char* name, float fallback) noexcept {
    const auto* root = convar_root(find_cvar(name));
    if (!root) {
        return fallback;
    }
    const std::uint32_t encoded = *reinterpret_cast<const std::uint32_t*>(root + 0x2C);
    const std::uint32_t decoded =
        encoded ^ static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(root));
    float value = 0.0f;
    std::memcpy(&value, &decoded, sizeof(value));
    return std::isfinite(value) ? value : fallback;
}

[[nodiscard]] std::int32_t cvar_get_int(const char* name, std::int32_t fallback) noexcept {
    const auto* root = convar_root(find_cvar(name));
    if (!root) {
        return fallback;
    }
    const std::uint32_t encoded = *reinterpret_cast<const std::uint32_t*>(root + 0x30);
    const std::uint32_t decoded =
        encoded ^ static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(root));
    return static_cast<std::int32_t>(decoded);
}

void surface_play_sound(const char* path) noexcept {
    if (!g_surface || !path) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const char*);
    get_vfunc<Fn>(g_surface, 82)(g_surface, path);
}

[[nodiscard]] bool mat_is_error(void* mat) noexcept {
    if (!mat) {
        return true;
    }
    using Fn = bool(__thiscall*)(void*);
    return get_vfunc<Fn>(mat, 42)(mat);
}

[[nodiscard]] void* find_material(const char* name, const char* group = nullptr) noexcept {
    if (!g_material_system || !name) {
        return nullptr;
    }
    using Fn = void*(__thiscall*)(void*, const char*, const char*, bool, const char*);
    void* mat = get_vfunc<Fn>(g_material_system, 84)(g_material_system, name, group, true, nullptr);
    return (mat && !mat_is_error(mat)) ? mat : nullptr;
}

void mat_inc_ref(void* mat) noexcept {
    if (!mat) {
        return;
    }
    using Fn = void(__thiscall*)(void*);
    get_vfunc<Fn>(mat, 12)(mat);
}

[[nodiscard]] void* mat_find_var(void* mat, const char* var_name) noexcept {
    if (!mat || !var_name) {
        return nullptr;
    }
    bool found = false;
    using Fn = void*(__thiscall*)(void*, const char*, bool*, bool);
    void* var = get_vfunc<Fn>(mat, 11)(mat, var_name, &found, false);
    return found ? var : nullptr;
}

void matvar_set_float(void* var, float value) noexcept {
    if (!var) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float);
    get_vfunc<Fn>(var, 4)(var, value);
}

void matvar_set_vec3(void* var, float x, float y, float z) noexcept {
    if (!var) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float, float, float);
    get_vfunc<Fn>(var, 11)(var, x, y, z);
}

// Reconstructed from primordial.bin sub_401F6570:
// Allocates KeyValues via vstdlib!KeyValuesSystem, loads VMT buffer, calls CreateMaterial [83].
[[nodiscard]] void* create_vmt_material(const char* mat_name, const char* vmt_body) noexcept {
    if (!g_material_system || !g_kv_ctor || !g_kv_load_from_buffer || !mat_name || !vmt_body) {
        return nullptr;
    }
    HMODULE vstdlib = GetModuleHandleA("vstdlib.dll");
    if (!vstdlib) {
        return nullptr;
    }
    using GetKvSysFn = void*(__cdecl*)();
    const auto get_kv_sys =
        reinterpret_cast<GetKvSysFn>(GetProcAddress(vstdlib, "KeyValuesSystem"));
    if (!get_kv_sys) {
        return nullptr;
    }
    void* kv_sys = get_kv_sys();
    if (!kv_sys) {
        return nullptr;
    }
    using AllocKvFn = void*(__thiscall*)(void*, std::int32_t);
    void* kv = get_vfunc<AllocKvFn>(kv_sys, 2)(kv_sys, 0x2C);
    if (!kv) {
        return nullptr;
    }
    std::memset(kv, 0, 0x2C);
    g_kv_ctor(kv, mat_name, kv_sys, nullptr);
    g_kv_load_from_buffer(kv, mat_name, vmt_body, nullptr, nullptr, nullptr, nullptr);

    using CreateMatFn = void*(__thiscall*)(void*, const char*, void*);
    void* mat = get_vfunc<CreateMatFn>(g_material_system, 83)(g_material_system, mat_name, kv);
    if (mat && !mat_is_error(mat)) {
        mat_inc_ref(mat);
        return mat;
    }
    return nullptr;
}

void mat_set_flag(void* mat, std::uint32_t flag, bool on) noexcept {
    if (!mat) {
        return;
    }
    using Fn = void(__thiscall*)(void*, std::uint32_t, bool);
    get_vfunc<Fn>(mat, 29)(mat, flag, on);
}

void mat_set_alpha(void* mat, float alpha) noexcept {
    if (!mat) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float);
    get_vfunc<Fn>(mat, 27)(mat, alpha);
}

void mat_set_color(void* mat, float r, float g, float b) noexcept {
    if (!mat) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float, float, float);
    get_vfunc<Fn>(mat, 28)(mat, r, g, b);
}

[[nodiscard]] const char* mat_get_group(void* mat) noexcept {
    if (!mat) {
        return "";
    }
    using Fn = const char*(__thiscall*)(void*);
    const char* grp = get_vfunc<Fn>(mat, 1)(mat);
    return grp ? grp : "";
}

[[nodiscard]] const char* get_model_name(const void* model) noexcept {
    if (!g_model_info || !model) {
        return nullptr;
    }
    using Fn = const char*(__thiscall*)(void*, const void*);
    return get_vfunc<Fn>(g_model_info, 3)(g_model_info, model);
}

[[nodiscard]] const StudioHdr* get_studio_model(const void* model) noexcept {
    if (!g_model_info || !model) {
        return nullptr;
    }
    using Fn = const StudioHdr*(__thiscall*)(void*, const void*);
    return get_vfunc<Fn>(g_model_info, 32)(g_model_info, model);
}

void render_view_set_blend(float blend) noexcept {
    if (!g_render_view) {
        return;
    }
    using Fn = void(__thiscall*)(void*, float);
    get_vfunc<Fn>(g_render_view, 4)(g_render_view, blend);
}

void render_view_set_color(float r, float g, float b) noexcept {
    if (!g_render_view) {
        return;
    }
    const float rgb[3] = {r, g, b};
    using Fn = void(__thiscall*)(void*, const float*);
    get_vfunc<Fn>(g_render_view, 6)(g_render_view, rgb);
}

void model_render_override(void* model_render, void* mat) noexcept {
    if (!model_render) {
        return;
    }
    using Fn = void(__thiscall*)(void*, void*, std::int32_t, std::int32_t);
    get_vfunc<Fn>(model_render, 1)(model_render, mat, 0, -1);
}

[[nodiscard]] void* renderable_from_dme(const ModelRenderInfo* info,
                                        const void* state) noexcept {
    if (info && info->renderable) {
        return info->renderable;
    }
    if (state) {
        return *reinterpret_cast<void* const*>(
            reinterpret_cast<const std::uint8_t*>(state) + 0x8);
    }
    return nullptr;
}

[[nodiscard]] void* entity_from_renderable(void* renderable) noexcept {
    if (!renderable) {
        return nullptr;
    }
    void** rvt = *reinterpret_cast<void***>(renderable);
    if (!rvt || !rvt[0]) {
        return nullptr;
    }
    using GetUnknownFn = void*(__thiscall*)(void*);
    void* unk = reinterpret_cast<GetUnknownFn>(rvt[0])(renderable);
    if (!unk) {
        return nullptr;
    }
    void** uvt = *reinterpret_cast<void***>(unk);
    if (!uvt || !uvt[7]) {
        return nullptr;
    }
    using GetBaseEntityFn = void*(__thiscall*)(void*);
    return reinterpret_cast<GetBaseEntityFn>(uvt[7])(unk);
}

[[nodiscard]] void* shadow_parent_renderable(void* renderable) noexcept {
    if (!renderable) {
        return nullptr;
    }
    void** rvt = *reinterpret_cast<void***>(renderable);
    if (!rvt || !rvt[25]) {
        return nullptr;
    }
    using GetShadowParentFn = void*(__thiscall*)(void*);
    return reinterpret_cast<GetShadowParentFn>(rvt[25])(renderable);
}

[[nodiscard]] bool is_cs_player(const sdk::PlayerEntity& ent) noexcept {
    if (!ent.valid()) {
        return false;
    }
    const engine::ClientClass* cc = ent.client_class();
    if (!cc || !cc->network_name || std::strcmp(cc->network_name, "CCSPlayer") != 0) {
        return false;
    }
    const std::int32_t idx = ent.entindex();
    return idx >= 1 && idx <= 64;
}

[[nodiscard]] void* resolve_attachment_owner(const engine::EngineClient& eng,
                                             const engine::NetvarManager& netvars,
                                             const ModelRenderInfo* info, const void* state,
                                             const char* model_name) noexcept {
    if (!info || !model_name) {
        return nullptr;
    }
    if (std::strstr(model_name, "shadow") != nullptr ||
        std::strstr(model_name, "weapons/v_") != nullptr ||
        std::strstr(model_name, "v_models/") != nullptr ||
        std::strstr(model_name, "v_sleeve") != nullptr) {
        return nullptr;
    }

    void* renderable = renderable_from_dme(info, state);
    void* ent_raw = (info->entity_index >= 0) ? eng.get_client_entity(info->entity_index) : nullptr;
    if (!ent_raw) {
        ent_raw = entity_from_renderable(renderable);
    }

    if (ent_raw) {
        const sdk::PlayerEntity ent(ent_raw);
        if (is_cs_player(ent)) {
            return nullptr;
        }
        const engine::ClientClass* cc = ent.client_class();
        if (cc && cc->network_name && std::strcmp(cc->network_name, "CCSRagdoll") == 0) {
            return nullptr;
        }
    }

    // 1. Primary path (CS:GO C_BaseWeaponWorldModel / C_PlayerAddonModel / C_EconWearable):
    // walk IClientRenderable::GetShadowParent() (vtable[25]) up to the owning CCSPlayer.
    void* cur_rend = renderable;
    for (int hop = 0; hop < 4 && cur_rend; ++hop) {
        void* parent_rend = shadow_parent_renderable(cur_rend);
        if (!parent_rend || parent_rend == cur_rend) {
            break;
        }
        void* parent_ent = entity_from_renderable(parent_rend);
        if (parent_ent && is_cs_player(sdk::PlayerEntity(parent_ent))) {
            return parent_ent;
        }
        cur_rend = parent_rend;
    }

    // 2. Fallback via DT_BaseEntity::moveparent (offset 0x148).
    const std::int32_t off_moveparent =
        netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("moveparent"));
    if (ent_raw && off_moveparent > 0) {
        void* cur_ent = ent_raw;
        for (int hop = 0; hop < 4 && cur_ent; ++hop) {
            const std::uint32_t parent_h = *reinterpret_cast<const std::uint32_t*>(
                reinterpret_cast<const std::uint8_t*>(cur_ent) + off_moveparent);
            void* parent_ent = eng.get_client_entity_from_handle(parent_h);
            if (!parent_ent || parent_ent == cur_ent) {
                break;
            }
            if (is_cs_player(sdk::PlayerEntity(parent_ent))) {
                return parent_ent;
            }
            cur_ent = parent_ent;
        }
    }

    // 3. Fallback for CBaseWeaponWorldModel via m_hCombatWeaponParent -> weapon m_hOwnerEntity.
    if (ent_raw) {
        const engine::ClientClass* cc = sdk::PlayerEntity(ent_raw).client_class();
        if (cc && cc->network_name &&
            std::strcmp(cc->network_name, "CBaseWeaponWorldModel") == 0) {
            const std::int32_t off_wpn = netvars.get_offset(
                engine::fnv1a_str("DT_BaseWeaponWorldModel"),
                engine::fnv1a_str("m_hCombatWeaponParent"));
            if (off_wpn > 0) {
                const std::uint32_t wpn_h = *reinterpret_cast<const std::uint32_t*>(
                    reinterpret_cast<const std::uint8_t*>(ent_raw) + off_wpn);
                if (void* wpn_raw = eng.get_client_entity_from_handle(wpn_h)) {
                    void* owner_raw = eng.get_client_entity_from_handle(
                        sdk::PlayerEntity(wpn_raw).owner_entity_handle(netvars));
                    if (owner_raw && is_cs_player(sdk::PlayerEntity(owner_raw))) {
                        return owner_raw;
                    }
                }
            }
        }
    }

    return nullptr;
}

[[nodiscard]] void* resolve_cinput(void* base_client) noexcept {
    if (!base_client) {
        return nullptr;
    }
    void** vtable = *reinterpret_cast<void***>(base_client);
    if (!vtable || !vtable[16]) {
        return nullptr;
    }
    // CS:GO 1.38.8.1 CHLClient::IN_ActivateMouse (vtable[16], 0x260A60):
    // A1 XX XX XX XX B9 XX XX XX XX FF 60 5C (mov ecx, g_pInput)
    const auto* code = reinterpret_cast<const std::uint8_t*>(vtable[16]);
    if (code[0] == 0xA1u && code[5] == 0xB9u) {
        return *reinterpret_cast<void* const*>(code + 6);
    }
    for (std::size_t i = 0; i < 16; ++i) {
        if (code[i] == 0xB9u) {
            return *reinterpret_cast<void* const*>(code + i + 1);
        }
    }
    return nullptr;
}

[[nodiscard]] bool world_to_screen(const float* m, const core::Vec3& p, float screen_w,
                                   float screen_h, float& out_x, float& out_y) noexcept {
    if (!m || screen_w <= 0.0f || screen_h <= 0.0f) {
        return false;
    }
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        return false;
    }
    const float cw = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
    if (!std::isfinite(cw) || cw < 0.001f) {
        return false;
    }
    const float inv_w = 1.0f / cw;
    const float cx = (m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3]) * inv_w;
    const float cy = (m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7]) * inv_w;
    if (!std::isfinite(cx) || !std::isfinite(cy)) {
        return false;
    }
    out_x = (screen_w * 0.5f) * (1.0f + cx);
    out_y = (screen_h * 0.5f) * (1.0f - cy);
    return std::isfinite(out_x) && std::isfinite(out_y);
}

[[nodiscard]] bool project_world_segment(const float* m, core::Vec3 a, core::Vec3 b,
                                         float screen_w, float screen_h, float& out_x0,
                                         float& out_y0, float& out_x1, float& out_y1) noexcept {
    if (!m || screen_w <= 0.0f || screen_h <= 0.0f) {
        return false;
    }
    constexpr float kNearW = 0.05f;
    const float wa = m[12] * a.x + m[13] * a.y + m[14] * a.z + m[15];
    const float wb = m[12] * b.x + m[13] * b.y + m[14] * b.z + m[15];
    if (!std::isfinite(wa) || !std::isfinite(wb) || (wa < kNearW && wb < kNearW)) {
        return false;
    }
    if (wa < kNearW) {
        const float denom = wb - wa;
        if (std::fabs(denom) < 1e-6f) {
            return false;
        }
        const float t = std::clamp((kNearW - wa) / denom, 0.0f, 1.0f);
        a = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    } else if (wb < kNearW) {
        const float denom = wa - wb;
        if (std::fabs(denom) < 1e-6f) {
            return false;
        }
        const float t = std::clamp((kNearW - wb) / denom, 0.0f, 1.0f);
        b = {b.x + (a.x - b.x) * t, b.y + (a.y - b.y) * t, b.z + (a.z - b.z) * t};
    }
    return world_to_screen(m, a, screen_w, screen_h, out_x0, out_y0) &&
           world_to_screen(m, b, screen_w, screen_h, out_x1, out_y1);
}

[[nodiscard]] core::Vec3 angle_to_forward(const core::Vec3& ang) noexcept {
    const float sp = std::sin(ang.x * kDegToRad);
    const float cp = std::cos(ang.x * kDegToRad);
    const float sy = std::sin(ang.y * kDegToRad);
    const float cy = std::cos(ang.y * kDegToRad);
    return {cp * cy, cp * sy, -sp};
}

void draw_world_circle(render::DrawListWrapper& dl, const float* w2s, const core::Vec3& center,
                       float radius, float screen_w, float screen_h, render::Color4u8 col,
                       int segments = 24) noexcept {
    ui::Point2i prev{};
    bool has_prev = false;
    for (int i = 0; i <= segments; ++i) {
        const float a = (static_cast<float>(i) / static_cast<float>(segments)) * (2.0f * kPi);
        const core::Vec3 pt{center.x + std::cos(a) * radius, center.y + std::sin(a) * radius,
                            center.z};
        float sx = 0.0f;
        float sy = 0.0f;
        if (world_to_screen(w2s, pt, screen_w, screen_h, sx, sy)) {
            const ui::Point2i cur{static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)};
            if (has_prev) {
                dl.add_line(prev, cur, col, 1.5f);
            }
            prev = cur;
            has_prev = true;
        } else {
            has_prev = false;
        }
    }
}

struct ScreenBox {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t w{};
    std::int32_t h{};
};

[[nodiscard]] bool compute_player_bbox(const float* w2s, const core::Vec3& origin,
                                       const core::Vec3& mins, const core::Vec3& maxs,
                                       float screen_w, float screen_h, ScreenBox& out) noexcept {
    const core::Vec3 bmin{origin.x + mins.x, origin.y + mins.y, origin.z + mins.z};
    const core::Vec3 bmax{origin.x + maxs.x, origin.y + maxs.y, origin.z + maxs.z};

    const core::Vec3 corners[8] = {
        {bmin.x, bmin.y, bmin.z}, {bmin.x, bmax.y, bmin.z}, {bmax.x, bmax.y, bmin.z},
        {bmax.x, bmin.y, bmin.z}, {bmin.x, bmin.y, bmax.z}, {bmin.x, bmax.y, bmax.z},
        {bmax.x, bmax.y, bmax.z}, {bmax.x, bmin.y, bmax.z},
    };

    float min_x = 1e9f;
    float min_y = 1e9f;
    float max_x = -1e9f;
    float max_y = -1e9f;
    for (const auto& c : corners) {
        float sx = 0.0f;
        float sy = 0.0f;
        if (!world_to_screen(w2s, c, screen_w, screen_h, sx, sy)) {
            return false;
        }
        min_x = std::min(min_x, sx);
        min_y = std::min(min_y, sy);
        max_x = std::max(max_x, sx);
        max_y = std::max(max_y, sy);
    }

    if (max_x < 0.0f || min_x > screen_w || max_y < 0.0f || min_y > screen_h) {
        return false;
    }

    const float bw = max_x - min_x;
    const float bh = max_y - min_y;
    if (bw < 2.0f || bh < 4.0f || bw > screen_w * 2.0f || bh > screen_h * 2.0f) {
        return false;
    }

    out.x = static_cast<std::int32_t>(std::floor(min_x));
    out.y = static_cast<std::int32_t>(std::floor(min_y));
    out.w = static_cast<std::int32_t>(std::ceil(bw));
    out.h = static_cast<std::int32_t>(std::ceil(bh));
    return true;
}

[[nodiscard]] const char* weapon_name_from_id(std::int16_t def_idx) noexcept {
    switch (def_idx) {
    case 1: return "DEAGLE";
    case 2: return "DUALIES";
    case 3: return "FIVE-SEVEN";
    case 4: return "GLOCK-18";
    case 7: return "AK-47";
    case 8: return "AUG";
    case 9: return "AWP";
    case 10: return "FAMAS";
    case 11: return "G3SG1";
    case 13: return "GALIL";
    case 14: return "M249";
    case 16: return "M4A4";
    case 17: return "MAC-10";
    case 19: return "P90";
    case 23: return "MP5-SD";
    case 24: return "UMP-45";
    case 25: return "XM1014";
    case 26: return "PP-BIZON";
    case 27: return "MAG-7";
    case 28: return "NEGEV";
    case 29: return "SAWED-OFF";
    case 30: return "TEC-9";
    case 31: return "ZEUS";
    case 32: return "P2000";
    case 33: return "MP7";
    case 34: return "MP9";
    case 35: return "NOVA";
    case 36: return "P250";
    case 38: return "SCAR-20";
    case 39: return "SG 553";
    case 40: return "SSG 08";
    case 42: case 59: return "KNIFE";
    case 43: return "FLASH";
    case 44: return "HE";
    case 45: return "SMOKE";
    case 46: return "MOLOTOV";
    case 47: return "DECOY";
    case 48: return "INCENDIARY";
    case 49: return "C4";
    case 60: return "M4A1-S";
    case 61: return "USP-S";
    case 63: return "CZ75";
    case 64: return "R8";
    default: return (def_idx >= 500) ? "KNIFE" : "WEAPON";
    }
}

[[nodiscard]] bool is_grenade_weapon(std::int16_t def_idx) noexcept {
    return def_idx >= 43 && def_idx <= 48;
}

[[nodiscard]] std::int32_t weapon_max_clip(std::int16_t def_idx) noexcept {
    switch (def_idx) {
    case 1: return 7;
    case 2: return 30;
    case 3: return 20;
    case 4: return 20;
    case 7: return 30;
    case 8: return 30;
    case 9: return 10;
    case 10: return 25;
    case 11: return 20;
    case 13: return 35;
    case 14: return 100;
    case 16: return 30;
    case 17: return 30;
    case 19: return 50;
    case 23: return 30;
    case 24: return 25;
    case 25: return 7;
    case 26: return 64;
    case 27: return 5;
    case 28: return 150;
    case 29: return 7;
    case 30: return 18;
    case 31: return 1;
    case 32: return 13;
    case 33: return 30;
    case 34: return 30;
    case 35: return 8;
    case 36: return 13;
    case 38: return 20;
    case 39: return 30;
    case 40: return 10;
    case 60: return 20;
    case 61: return 12;
    case 63: return 12;
    case 64: return 8;
    default: return 30;
    }
}

[[nodiscard]] render::WeaponIconId weapon_icon_from_id(std::int16_t def_idx) noexcept {
    switch (def_idx) {
    case 11: // G3SG1
    case 38: // SCAR-20
        return render::WeaponIconId::scar20;
    case 40: // SSG 08
        return render::WeaponIconId::ssg08;
    case 9: // AWP
        return render::WeaponIconId::awp;
    case 1: // Desert Eagle
        return render::WeaponIconId::deagle;
    case 64: // R8 Revolver
        return render::WeaponIconId::revolver;
    case 2:  // Dual Berettas
    case 3:  // Five-SeveN
    case 4:  // Glock-18
    case 30: // Tec-9
    case 32: // P2000
    case 36: // P250
    case 63: // CZ75-Auto
        return render::WeaponIconId::glock;
    case 61: // USP-S
        return render::WeaponIconId::usp_silencer;
    case 7:  // AK-47
    case 8:  // AUG
    case 10: // FAMAS
    case 13: // Galil AR
    case 16: // M4A4
    case 39: // SG 553
    case 60: // M4A1-S
        return render::WeaponIconId::ak47;
    case 31: // Zeus x27
        return render::WeaponIconId::taser;
    case 17: // MAC-10
    case 19: // P90
    case 23: // MP5-SD
    case 24: // UMP-45
    case 26: // PP-Bizon
    case 33: // MP7
    case 34: // MP9
        return render::WeaponIconId::p90;
    case 25: // XM1014
    case 27: // MAG-7
    case 29: // Sawed-Off
    case 35: // Nova
        return render::WeaponIconId::nova;
    case 14: // M249
    case 28: // Negev
        return render::WeaponIconId::negev;
    default:
        return render::WeaponIconId::none;
    }
}

// Reconstructed from primordial.bin sub_401FE010:
// Elliptical screen orbit (rx = dist/100 * (w*0.5 - sz), ry = (h/w) * rx) + rotated triangle.
[[nodiscard]] ScreenBox draw_direction_arrow(render::DrawListWrapper& dl,
                                             const core::Vec3& local_origin,
                                             const core::Vec3& target_origin, float view_yaw_deg,
                                             std::int32_t screen_w, std::int32_t screen_h,
                                             float dist_pct, float arrow_size,
                                             render::Color4u8 col) noexcept {
    const float dx = target_origin.x - local_origin.x;
    const float dy = target_origin.y - local_origin.y;
    const float target_yaw_deg = std::atan2(dy, dx) * (180.0f / kPi);
    const float rot_deg = (view_yaw_deg - target_yaw_deg) - 90.0f;
    const float rot_rad = rot_deg * kDegToRad;

    const float half_w = static_cast<float>(screen_w) * 0.5f;
    const float half_h = static_cast<float>(screen_h) * 0.5f;
    const float sz = std::clamp(arrow_size, 5.0f, 32.0f);
    const float rx = std::floor((std::clamp(dist_pct, 5.0f, 100.0f) / 100.0f) * (half_w - sz));
    const float ry = (static_cast<float>(screen_h) / static_cast<float>(screen_w)) * rx;

    const float cx = std::floor(std::cos(rot_rad) * rx + half_w);
    const float cy = std::floor(std::sin(rot_rad) * ry + half_h);

    const float tri_rad = (rot_deg + 90.0f) * kDegToRad;
    const float ct = std::cos(tri_rad);
    const float st = std::sin(tri_rad);

    auto rot_pt = [&](float lx, float ly) -> ui::Point2i {
        return {static_cast<std::int32_t>(cx + lx * ct - ly * st),
                static_cast<std::int32_t>(cy + ly * ct + lx * st)};
    };

    const ui::Point2i p0 = rot_pt(-sz * 0.5f, 0.0f);
    const ui::Point2i p1 = rot_pt(0.0f, -sz);
    const ui::Point2i p2 = rot_pt(sz * 0.5f, 0.0f);

    dl.add_triangle_filled(p0, p1, p2, col);

    const std::int32_t min_x = std::min({p0.x, p1.x, p2.x});
    const std::int32_t max_x = std::max({p0.x, p1.x, p2.x});
    const std::int32_t min_y = std::min({p0.y, p1.y, p2.y});
    const std::int32_t max_y = std::max({p0.y, p1.y, p2.y});
    return {min_x - 3, min_y - 3, (max_x - min_x) + 6, (max_y - min_y) + 6};
}

void draw_skeleton_chain_points(render::DrawListWrapper& dl, const core::Vec3* pts_3d,
                                std::size_t count, const float* w2s, float screen_w,
                                float screen_h, render::Color4u8 col) noexcept {
    ui::Point2i pts[8]{};
    for (std::size_t i = 0; i < count; ++i) {
        float sx = 0.0f, sy = 0.0f;
        if (!world_to_screen(w2s, pts_3d[i], screen_w, screen_h, sx, sy)) {
            return;
        }
        pts[i] = {static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)};
    }
    for (std::size_t i = 0; i + 1 < count; ++i) {
        dl.add_line(pts[i], pts[i + 1], col, 1.0f);
    }
}

[[nodiscard]] bool extract_skeleton_chains(const sdk::PlayerEntity& ent, const core::Vec3& origin,
                                           EspPlayerSnapshot& out) noexcept {
    const void* mdl = ent.get_model();
    const StudioHdr* hdr = get_studio_model(mdl);
    const StudioHitboxSet* set = hdr ? hdr->hitbox_set(0) : nullptr;
    if (!set || set->num_hitboxes <= 0) {
        return false;
    }

    static constexpr std::int32_t kSpine[5] = {0, 1, 6, 5, 3};
    static constexpr std::int32_t kArms[7] = {14, 18, 17, 1, 15, 16, 13};
    static constexpr std::int32_t kLegs[7] = {12, 10, 8, 3, 7, 9, 11};

    auto try_fill = [&](const core::Matrix3x4* bones, std::int32_t bone_count) noexcept -> bool {
        if (!bones || bone_count <= 0) {
            return false;
        }
        auto read_chain = [&](const std::int32_t* chain, std::size_t count,
                              core::Vec3* dst) noexcept -> bool {
            for (std::size_t k = 0; k < count; ++k) {
                const StudioBbox* hb = set->hitbox(chain[k]);
                if (!hb || hb->bone < 0 || hb->bone >= bone_count) {
                    return false;
                }
                const auto& m = bones[hb->bone].m;
                const core::Vec3 p{m[0][3], m[1][3], m[2][3]};
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    return false;
                }
                const float dx = p.x - origin.x;
                const float dy = p.y - origin.y;
                const float dz = p.z - origin.z;
                if ((dx * dx + dy * dy + dz * dz) > 128.0f * 128.0f) {
                    return false;
                }
                dst[k] = p;
            }
            return true;
        };
        return read_chain(kSpine, 5, out.spine.data()) &&
               read_chain(kArms, 7, out.arms.data()) &&
               read_chain(kLegs, 7, out.legs.data());
    };

    const core::Matrix3x4* cached_bones = nullptr;
    std::int32_t cached_count = 0;
    return ent.cached_bone_data(cached_bones, cached_count) &&
           try_fill(cached_bones, cached_count);
}

// 1:1 from primordial.bin sub_401FFF80 + sub_401FD350 + 0x4065D540:
// draws 3 exact hitbox-bone polylines (Spine, Arms, Legs) using StudioHitboxSet(0) and m_CachedBoneData.
void draw_player_skeleton(render::DrawListWrapper& dl, const sdk::PlayerEntity& ent,
                          const core::Vec3& origin, const float* w2s, float screen_w,
                          float screen_h, render::Color4u8 col) noexcept {
    EspPlayerSnapshot tmp{};
    tmp.origin = origin;
    if (!extract_skeleton_chains(ent, origin, tmp)) {
        return;
    }
    draw_skeleton_chain_points(dl, tmp.spine.data(), tmp.spine.size(), w2s, screen_w, screen_h, col);
    draw_skeleton_chain_points(dl, tmp.arms.data(), tmp.arms.size(), w2s, screen_w, screen_h, col);
    draw_skeleton_chain_points(dl, tmp.legs.data(), tmp.legs.size(), w2s, screen_w, screen_h, col);
}

void render_custom_scope(render::DrawListWrapper& dl, std::int32_t screen_w,
                         std::int32_t screen_h) noexcept {
    const bool remove_arc = ui::cfg_bool("k440");
    const std::size_t scope_type = ui::cfg_index("k469", 0);
    if (!remove_arc && scope_type == 0) {
        return;
    }

    const std::int32_t cx = screen_w / 2;
    const std::int32_t cy = screen_h / 2;
    if (scope_type == 0) {
        // Default full-screen thin black lines when Scope Arc is removed
        const render::Color4u8 black{0, 0, 0, 220};
        dl.add_line({0, cy}, {screen_w, cy}, black, 1.0f);
        dl.add_line({cx, 0}, {cx, screen_h}, black, 1.0f);
        return;
    }

    const render::Color4u8 col = ui::cfg_color("k470");
    const std::int32_t len =
        std::clamp(static_cast<std::int32_t>(ui::cfg_float("k471", 20.0f)), 4, screen_w / 2);
    const std::int32_t gap =
        std::clamp(static_cast<std::int32_t>(ui::cfg_float("k472", 5.0f)), 0, 60);

    if (scope_type == 2) {
        // 1.6 style: full lines + inner tick marks
        dl.add_line({0, cy}, {cx - gap, cy}, col, 1.0f);
        dl.add_line({cx + gap, cy}, {screen_w, cy}, col, 1.0f);
        dl.add_line({cx, 0}, {cx, cy - gap}, col, 1.0f);
        dl.add_line({cx, cy + gap}, {cx, screen_h}, col, 1.0f);
    } else if (scope_type == 3) {
        // Minimalist: short gradient arms fading outward
        const render::Color4u8 fade{col.r, col.g, col.b, 0};
        dl.add_gradient_rect({cx + gap, cy}, {len, 1}, col, fade, true);
        dl.add_gradient_rect({cx - gap - len, cy}, {len, 1}, fade, col, true);
        dl.add_gradient_rect({cx, cy + gap}, {1, len}, col, fade, false);
        dl.add_gradient_rect({cx, cy - gap - len}, {1, len}, fade, col, false);
    } else {
        // Static: crisp symmetric arms with gap
        dl.add_line({cx - gap - len, cy}, {cx - gap, cy}, col, 1.0f);
        dl.add_line({cx + gap, cy}, {cx + gap + len, cy}, col, 1.0f);
        dl.add_line({cx, cy - gap - len}, {cx, cy - gap}, col, 1.0f);
        dl.add_line({cx, cy + gap}, {cx, cy + gap + len}, col, 1.0f);
    }
}

void render_crosshair_extras(render::DrawListWrapper& dl, const sdk::PlayerEntity& /*local*/,
                             std::int32_t screen_w, std::int32_t screen_h) noexcept {
    const std::int32_t cx = screen_w / 2;
    const std::int32_t cy = screen_h / 2;

    CrosshairGameCache ch{};
    {
        std::scoped_lock lock(g_crosshair_mtx);
        ch = g_crosshair_cache;
    }

    // Spread Crosshair (k509 / k510) — original Primordial radial gradient filled circle
    if (ui::cfg_bool("k509") && ch.has_spread && ch.spread_cone > 0.0005f) {
        const float fov_deg = std::clamp(90.0f + ui::cfg_float("k411", 0.0f), 40.0f, 140.0f);
        const float half_fov_tan = std::tan(fov_deg * 0.5f * kDegToRad);
        const float radius = std::clamp(
            (ch.spread_cone / std::max(0.1f, half_fov_tan)) * (static_cast<float>(screen_h) * 0.5f),
            3.0f, static_cast<float>(screen_h) * 0.45f);
        const render::Color4u8 col = ui::cfg_color("k510");
        dl.add_circle_filled_gradient({cx, cy}, radius, {col.r, col.g, col.b, 0}, col, 48);
    }

    // Penetration Crosshair (k511 / k512=can penetrate / k513=cannot penetrate)
    if (ui::cfg_bool("k511")) {
        const render::Color4u8 col =
            (ch.has_wall && !ch.can_penetrate) ? ui::cfg_color("k513") : ui::cfg_color("k512");
        dl.add_filled_rect({cx - 1, cy - 1}, {3, 3}, {0, 0, 0, 200});
        dl.add_filled_rect({cx, cy}, {1, 1}, col);
    }
}

void update_crosshair_and_warnings_game_thread() noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    const bool local_alive = local.valid() && local.health(netvars) > 0;

    // 1. Real weapon Spread + Inaccuracy + Penetration wall trace (game thread safe)
    CrosshairGameCache ch{};
    if (local_alive) {
        void* wpn_raw = eng.get_client_entity_from_handle(local.active_weapon_handle(netvars));
        const sdk::WeaponEntity wpn(wpn_raw);
        if (wpn.valid()) {
            const std::int16_t def_idx = wpn.item_definition_index(netvars);
            if (!is_grenade_weapon(def_idx) && def_idx != 42 && def_idx != 59 && def_idx != 49) {
                void** wvt = *reinterpret_cast<void***>(wpn_raw);
                if (wvt && wvt[453] && wvt[483]) {
                    using FloatFn = float(__thiscall*)(void*);
                    const float sp = reinterpret_cast<FloatFn>(wvt[453])(wpn_raw);
                    const float inacc = reinterpret_cast<FloatFn>(wvt[483])(wpn_raw);
                    if (std::isfinite(sp) && std::isfinite(inacc)) {
                        ch.spread_cone = std::max(0.0f, sp + inacc);
                        ch.has_spread = true;
                    }
                }
            }
        }

        if (ui::cfg_bool("k511") && g_engine_trace) {
            using TraceRayFn = void(__thiscall*)(void*, const TraceRayDesc&, std::uint32_t,
                                                 ITraceFilter*, GameTrace*);
            void** tvt = *reinterpret_cast<void***>(g_engine_trace);
            if (tvt && tvt[5]) {
                auto trace_ray = reinterpret_cast<TraceRayFn>(tvt[5]);
                core::Vec3 ang{};
                eng.get_view_angles(ang);
                const core::Vec3 fwd = angle_to_forward(ang);
                const core::Vec3 orig = local.abs_origin();
                const core::Vec3 voff = local.view_offset(netvars);
                const core::Vec3 eye{orig.x + voff.x, orig.y + voff.y, orig.z + voff.z};
                const core::Vec3 far_pt{eye.x + fwd.x * 8192.0f, eye.y + fwd.y * 8192.0f,
                                        eye.z + fwd.z * 8192.0f};
                TraceRayDesc ray{};
                ray.init_hull(eye, far_pt, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
                TraceFilterSkipEntity filter(local.raw());
                GameTrace tr{};
                constexpr std::uint32_t kMaskShot = 0x46004003u;
                trace_ray(g_engine_trace, ray, kMaskShot, &filter, &tr);
                if (tr.fraction < 1.0f && !tr.allsolid) {
                    ch.has_wall = true;
                    // Probe 40 units past the hit surface to test wall thickness / exit
                    const core::Vec3 probe{tr.endpos.x + fwd.x * 40.0f,
                                           tr.endpos.y + fwd.y * 40.0f,
                                           tr.endpos.z + fwd.z * 40.0f};
                    TraceRayDesc back_ray{};
                    back_ray.init_hull(probe, tr.endpos, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
                    GameTrace back_tr{};
                    trace_ray(g_engine_trace, back_ray, kMaskShot, &filter, &back_tr);
                    ch.can_penetrate = (!back_tr.startsolid && back_tr.fraction < 1.0f);
                }
            }
        }
    }
    {
        std::scoped_lock lock(g_crosshair_mtx);
        g_crosshair_cache = ch;
    }

    // 2. Thrown Grenade Warning trajectory simulation (primordial.bin sub_402031E0)
    std::vector<GrenadeWarningEntry> warnings;
    if (ui::cfg_bool("k402") && g_engine_trace) {
        using TraceRayFn = void(__thiscall*)(void*, const TraceRayDesc&, std::uint32_t,
                                             ITraceFilter*, GameTrace*);
        void** tvt = *reinterpret_cast<void***>(g_engine_trace);
        if (tvt && tvt[5]) {
            auto trace_ray = reinterpret_cast<TraceRayFn>(tvt[5]);
            const std::int32_t highest = std::clamp(eng.get_highest_entity_index(), 64, 2048);
            constexpr float kStep = 1.0f / 64.0f;
            constexpr float kGravity = 800.0f * 0.4f;
            constexpr std::uint32_t kGrenadeMask = 0x4208608Bu;
            constexpr core::Vec3 kMins{-2.0f, -2.0f, -2.0f};
            constexpr core::Vec3 kMaxs{2.0f, 2.0f, 2.0f};

            for (std::int32_t i = 65; i <= highest; ++i) {
                void* raw = eng.get_client_entity(i);
                if (!raw) {
                    continue;
                }
                const sdk::PlayerEntity ent(raw);
                if (ent.dormant()) {
                    continue;
                }
                const engine::ClientClass* cc = ent.client_class();
                if (!cc || !cc->network_name ||
                    std::strstr(cc->network_name, "Projectile") == nullptr) {
                    continue;
                }
                const core::Vec3 vel0 = ent.velocity(netvars);
                const float spd_sq = vel0.x * vel0.x + vel0.y * vel0.y + vel0.z * vel0.z;
                if (spd_sq < 25.0f) {
                    continue;
                }
                std::int16_t wid = 44;
                if (std::strstr(cc->network_name, "Molotov")) wid = 46;
                else if (std::strstr(cc->network_name, "Smoke")) wid = 45;
                else if (std::strstr(cc->network_name, "Decoy")) wid = 47;

                GrenadeWarningEntry entry{};
                entry.weapon_id = wid;
                const std::int32_t off_thrower = netvars.get_offset(
                    engine::fnv1a_str("DT_BaseCSGrenadeProjectile"), engine::fnv1a_str("m_hThrower"));
                if (off_thrower > 0 && local.valid()) {
                    const std::uint32_t th = *reinterpret_cast<const std::uint32_t*>(
                        reinterpret_cast<const std::uint8_t*>(raw) + off_thrower);
                    const sdk::PlayerEntity thrower(eng.get_client_entity_from_handle(th));
                    if (thrower.valid() && thrower.team(netvars) == local.team(netvars)) {
                        entry.is_friendly = true;
                    }
                }
                core::Vec3 pos = ent.abs_origin();
                core::Vec3 vel = vel0;
                entry.points.reserve(96);
                entry.points.push_back(pos);
                TraceFilterSkipEntity filter(raw);

                for (int tick = 0; tick < 96; ++tick) {
                    const float new_vz = vel.z - kGravity * kStep;
                    const core::Vec3 next{pos.x + vel.x * kStep, pos.y + vel.y * kStep,
                                          pos.z + (vel.z + new_vz) * 0.5f * kStep};
                    vel.z = new_vz;
                    TraceRayDesc ray{};
                    ray.init_hull(pos, next, kMins, kMaxs);
                    GameTrace tr{};
                    trace_ray(g_engine_trace, ray, kGrenadeMask, &filter, &tr);
                    pos = tr.endpos;
                    entry.points.push_back(pos);
                    if (tr.fraction < 1.0f && !tr.allsolid) {
                        if (wid == 46 && tr.plane.normal.z > 0.866f) {
                            break;
                        }
                        const float backoff =
                            2.0f * (vel.x * tr.plane.normal.x + vel.y * tr.plane.normal.y +
                                    vel.z * tr.plane.normal.z);
                        vel.x = (vel.x - backoff * tr.plane.normal.x) * 0.45f;
                        vel.y = (vel.y - backoff * tr.plane.normal.y) * 0.45f;
                        vel.z = (vel.z - backoff * tr.plane.normal.z) * 0.45f;
                        if (tr.plane.normal.z > 0.7f &&
                            (vel.x * vel.x + vel.y * vel.y + vel.z * vel.z) < 400.0f) {
                            break;
                        }
                    }
                }
                entry.end_pos = pos;
                warnings.push_back(std::move(entry));
            }
        }
    }
    {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_warnings = std::move(warnings);
    }

    // 3. Player Visible Only (k330) line-of-sight cache (game thread safe)
    if (local_alive && ui::cfg_bool("k330") && g_engine_trace) {
        using TraceRayFn = void(__thiscall*)(void*, const TraceRayDesc&, std::uint32_t,
                                             ITraceFilter*, GameTrace*);
        void** tvt = *reinterpret_cast<void***>(g_engine_trace);
        if (tvt && tvt[5]) {
            auto trace_ray = reinterpret_cast<TraceRayFn>(tvt[5]);
            const core::Vec3 lorig = local.abs_origin();
            const core::Vec3 lvoff = local.view_offset(netvars);
            const core::Vec3 leye{lorig.x + lvoff.x, lorig.y + lvoff.y, lorig.z + lvoff.z};
            const std::int32_t max_c = std::clamp(eng.get_max_clients(), 1, 64);
            TraceFilterSkipEntity filter(local.raw());
            constexpr std::uint32_t kMaskVis = 0x4600400Bu;
            for (std::int32_t i = 1; i <= max_c; ++i) {
                void* eraw = eng.get_client_entity(i);
                if (!eraw || eraw == local.raw()) {
                    g_player_visible[static_cast<std::size_t>(i)].store(false,
                                                                        std::memory_order_relaxed);
                    continue;
                }
                const sdk::PlayerEntity ent(eraw);
                if (ent.dormant() || ent.health(netvars) <= 0) {
                    g_player_visible[static_cast<std::size_t>(i)].store(false,
                                                                        std::memory_order_relaxed);
                    continue;
                }
                const core::Vec3 eorig = ent.abs_origin();
                const core::Vec3 evoff = ent.view_offset(netvars);
                const core::Vec3 target{eorig.x, eorig.y, eorig.z + evoff.z * 0.75f};
                TraceRayDesc ray{};
                ray.init_hull(leye, target, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
                GameTrace tr{};
                trace_ray(g_engine_trace, ray, kMaskVis, &filter, &tr);
                g_player_visible[static_cast<std::size_t>(i)].store(
                    tr.fraction > 0.97f || tr.entity == eraw, std::memory_order_relaxed);
            }
        }
    } else {
        for (auto& v : g_player_visible) {
            v.store(true, std::memory_order_relaxed);
        }
    }
}

// 1:1 from primordial.bin sub_402031E0 + sub_402057C0 + sub_40205E00 + sub_402063C0:
// runs on the game thread (DoPostScreenSpaceEffects) using EngineTraceClient004 hull traces.
void update_grenade_prediction_game_thread() noexcept {
    if (!ui::cfg_bool("k460") || !g_engine_trace) {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        return;
    }
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    if (!local.valid() || local.health(netvars) <= 0) {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        return;
    }
    const sdk::WeaponEntity wpn(
        eng.get_client_entity_from_handle(local.active_weapon_handle(netvars)));
    if (!wpn.valid()) {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        return;
    }
    const std::int16_t def_idx = wpn.item_definition_index(netvars);
    if (!is_grenade_weapon(def_idx) || wpn.redraw(netvars)) {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        return;
    }

    const auto& cvars = engine::get_cvars();
    const auto& pred = engine::get_prediction();
    const auto& trace_mgr = engine::get_trace();
    const void* weapon_info = pred.get_weapon_info(def_idx);

    core::Vec3 view_ang{};
    eng.get_view_angles(view_ang);

    misc::GrenadeLaunchPreview launch{};
    if (!misc::compute_visual_grenade_launch(local, wpn, weapon_info, netvars, cvars, trace_mgr,
                                             pred, view_ang, ui::cfg_bool("k586"), launch)) {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        return;
    }

    core::Vec3 pos = launch.position;
    core::Vec3 vel = launch.velocity;

    using TraceRayFn = void(__thiscall*)(void*, const TraceRayDesc&, std::uint32_t, ITraceFilter*,
                                         GameTrace*);
    using GetPointContentsWorldOnlyFn = std::int32_t(__thiscall*)(void*, const core::Vec3&,
                                                                  std::int32_t);
    auto trace_ray = get_vfunc<TraceRayFn>(g_engine_trace, 5);
    auto get_point_contents = get_vfunc<GetPointContentsWorldOnlyFn>(g_engine_trace, 1);
    if (!trace_ray) {
        return;
    }

    const auto* globals = pred.globals();
    const float step =
        (globals && globals->interval_per_tick > 0.001f) ? globals->interval_per_tick
                                                         : (1.0f / 64.0f);
    const float gravity =
        std::max(100.0f, cvars.get_float("sv_gravity", 800.0f)) * 0.4f; // sv_gravity * 0.4f
    const float molotov_time =
        std::max(0.2f, cvars.get_float("molotov_throw_detonate_time", 2.0f));
    constexpr std::uint32_t kGrenadeMask = 0x4208608Bu; // primordial.bin sub_40205E00
    constexpr core::Vec3 kMins{-2.0f, -2.0f, -2.0f};
    constexpr core::Vec3 kMaxs{2.0f, 2.0f, 2.0f};

    TraceFilterSkipEntity filter(local.raw());
    std::vector<core::Vec3> pts;
    std::vector<core::Vec3> bounces;
    pts.reserve(256);

    const float detonate_time = (def_idx == 46 || def_idx == 48)
                                    ? molotov_time
                                    : ((def_idx == 45 || def_idx == 47) ? 3.5f : 1.5f);
    const int max_ticks = std::clamp(static_cast<int>(detonate_time / step + 0.5f), 1, 512);

    for (int tick = 0; tick < max_ticks; ++tick) {
        // Gravity half-step integration (sub_402057C0)
        const float new_vz = vel.z - gravity * step;
        const core::Vec3 move{vel.x * step, vel.y * step, (vel.z + new_vz) * 0.5f * step};
        vel.z = new_vz;

        const core::Vec3 next{pos.x + move.x, pos.y + move.y, pos.z + move.z};
        TraceRayDesc ray{};
        ray.init_hull(pos, next, kMins, kMaxs);
        GameTrace tr{};
        trace_ray(g_engine_trace, ray, kGrenadeMask, &filter, &tr);

        pos = tr.endpos;
        pts.push_back(pos);

        if (tr.fraction < 1.0f && !tr.allsolid) {
            bounces.push_back(pos);

            // Molotov / Incendiary detonates on floor surface (normal.z > cos(30 deg) ~ 0.866)
            if ((def_idx == 46 || def_idx == 48) && tr.plane.normal.z > 0.866f) {
                break;
            }

            // Bounce reflection (sub_402063C0)
            constexpr float kElasticity = 0.45f; // clamp(surface_elasticity * 0.45f, 0.0f, 0.9f)
            const float backoff =
                2.0f * (vel.x * tr.plane.normal.x + vel.y * tr.plane.normal.y + vel.z * tr.plane.normal.z);
            auto clip_comp = [](float v) noexcept { return (v > -0.1f && v < 0.1f) ? 0.0f : v; };
            float rx = clip_comp(vel.x - backoff * tr.plane.normal.x) * kElasticity;
            float ry = clip_comp(vel.y - backoff * tr.plane.normal.y) * kElasticity;
            float rz = clip_comp(vel.z - backoff * tr.plane.normal.z) * kElasticity;

            if (tr.plane.normal.z > 0.7f) {
                const float spd_sq = rx * rx + ry * ry + rz * rz;
                if (spd_sq > 96000.0f) {
                    const float spd = std::sqrt(spd_sq);
                    const float dot =
                        (rx * tr.plane.normal.x + ry * tr.plane.normal.y + rz * tr.plane.normal.z) / spd;
                    if (dot > 0.5f) {
                        const float scale = (1.0f - dot) + 0.5f;
                        rx *= scale;
                        ry *= scale;
                        rz *= scale;
                    }
                }
                if (spd_sq < 400.0f) {
                    vel = {0.0f, 0.0f, 0.0f};
                    if (def_idx == 45 || def_idx == 47) {
                        break; // Smoke / Decoy detonates at rest
                    }
                    continue;
                }
            }

            vel = {rx, ry, rz};
            const float rem = (1.0f - tr.fraction) * step;
            const core::Vec3 slide{pos.x + vel.x * rem, pos.y + vel.y * rem, pos.z + vel.z * rem};
            TraceRayDesc ray2{};
            ray2.init_hull(pos, slide, kMins, kMaxs);
            GameTrace tr2{};
            trace_ray(g_engine_trace, ray2, kGrenadeMask, &filter, &tr2);
            pos = tr2.endpos;
            pts.push_back(pos);
        }

        // Water drag (sub_402057C0: GetPointContents & 0x4030 -> vel.z *= 0.5f)
        if (get_point_contents) {
            const core::Vec3 water_pt{pos.x, pos.y, pos.z - 2.0f};
            if ((get_point_contents(g_engine_trace, water_pt, 0x4030) & 0x4030) != 0) {
                vel.z *= 0.5f;
            }
        }
    }

    std::scoped_lock lock(g_grenade_mtx);
    g_grenade_cache.valid = !pts.empty();
    g_grenade_cache.weapon_id = def_idx;
    g_grenade_cache.points = std::move(pts);
    g_grenade_cache.bounces = std::move(bounces);
    g_grenade_cache.end_pos = pos;
}

void render_grenade_prediction(render::DrawListWrapper& dl, const sdk::PlayerEntity& /*local*/,
                               const float* w2s, float screen_w, float screen_h) noexcept {
    if (!ui::cfg_bool("k460")) {
        return;
    }
    GrenadePredCache snap{};
    {
        std::scoped_lock lock(g_grenade_mtx);
        if (!g_grenade_cache.valid || g_grenade_cache.points.size() < 2) {
            return;
        }
        snap = g_grenade_cache;
    }

    const render::Color4u8 path_col = ui::cfg_color("k461");
    const render::Color4u8 impact_col = ui::cfg_color("k462");
    const bool draw_rad = ui::cfg_bool("k463");
    const render::Color4u8 rad_col = ui::cfg_color("k464");

    ui::Point2i prev{};
    bool has_prev = false;
    for (const auto& pt : snap.points) {
        float sx = 0.0f, sy = 0.0f;
        if (world_to_screen(w2s, pt, screen_w, screen_h, sx, sy)) {
            const ui::Point2i cur{static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)};
            if (has_prev) {
                dl.add_line(prev, cur, path_col, 1.5f);
            }
            prev = cur;
            has_prev = true;
        } else {
            has_prev = false;
        }
    }

    for (const auto& bp : snap.bounces) {
        float bx = 0.0f, by = 0.0f;
        if (world_to_screen(w2s, bp, screen_w, screen_h, bx, by)) {
            dl.add_filled_rect({static_cast<std::int32_t>(bx) - 2, static_cast<std::int32_t>(by) - 2},
                               {5, 5}, impact_col);
        }
    }

    float ex = 0.0f, ey = 0.0f;
    if (world_to_screen(w2s, snap.end_pos, screen_w, screen_h, ex, ey)) {
        dl.add_circle_filled({static_cast<std::int32_t>(ex), static_cast<std::int32_t>(ey)}, 3.5f,
                             impact_col, 12);
    }
    if (draw_rad) {
        const float blast_r =
            (snap.weapon_id == 45) ? 144.0f : ((snap.weapon_id == 46 || snap.weapon_id == 48) ? 130.0f : 120.0f);
        draw_world_circle(dl, w2s, snap.end_pos, blast_r, screen_w, screen_h, rad_col, 28);
    }
}

void render_world_items_esp(render::DrawListWrapper& dl, const float* w2s, float screen_w,
                            float screen_h) noexcept {
    const std::size_t dropped_wpn_mode = ui::cfg_index("k392", 0);
    const bool bomb_screen = ui::cfg_multi("k398", 0);
    const bool bomb_world = ui::cfg_multi("k398", 1);
    const bool dropped_defuser = ui::cfg_bool("k400");
    const bool gren_proj = ui::cfg_bool("k402");
    const bool fire_outline = ui::cfg_bool("k408");
    if (dropped_wpn_mode == 0 && !bomb_screen && !bomb_world && !dropped_defuser && !gren_proj &&
        !fire_outline) {
        return;
    }

    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    const std::int32_t highest = std::clamp(eng.get_highest_entity_index(), 64, 2048);

    const render::Color4u8 wpn_col = ui::cfg_color("k393");
    const bool show_ammo_txt = ui::cfg_multi("k395", 0);
    const bool show_ammo_bar = ui::cfg_multi("k395", 1);
    const render::Color4u8 ammo_bar_col = ui::cfg_color("k396");
    const render::Color4u8 ammo_txt_col = ui::cfg_color("k397");
    const render::Color4u8 bomb_col = ui::cfg_color("k399");
    const render::Color4u8 def_col = ui::cfg_color("k401");
    const render::Color4u8 gren_col = ui::cfg_color("k404");
    const render::Color4u8 fire_col = ui::cfg_color("k410");

    for (std::int32_t i = 65; i <= highest; ++i) {
        void* raw = eng.get_client_entity(i);
        if (!raw) {
            continue;
        }
        const sdk::PlayerEntity ent(raw);
        if (ent.dormant()) {
            continue;
        }
        const engine::ClientClass* cc = ent.client_class();
        if (!cc || !cc->network_name) {
            continue;
        }
        const char* cname = cc->network_name;
        const core::Vec3 origin = ent.origin(netvars);
        if (origin.x == 0.0f && origin.y == 0.0f && origin.z == 0.0f) {
            continue;
        }

        // Planted C4
        if ((bomb_screen || bomb_world) && std::strcmp(cname, "CPlantedC4") == 0) {
            const bool defused = ent.c4_defused(netvars);
            const char* label = defused ? "C4 [DEFUSED]" : "PLANTED C4";
            if (bomb_world) {
                float sx = 0.0f, sy = 0.0f;
                if (world_to_screen(w2s, origin, screen_w, screen_h, sx, sy)) {
                    dl.add_text_bold({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)},
                                     bomb_col, label, render::TextAlign::center,
                                     render::text_dropshadow);
                }
            }
            if (bomb_screen) {
                dl.add_text_bold({static_cast<std::int32_t>(screen_w) / 2, 42}, bomb_col, label,
                                 render::TextAlign::center, render::text_dropshadow);
            }
            continue;
        }

        // Dropped C4
        if (bomb_world && std::strcmp(cname, "CC4") == 0 &&
            ent.owner_entity_handle(netvars) == 0xFFFFFFFFu) {
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, origin, screen_w, screen_h, sx, sy)) {
                dl.add_text_small({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)},
                                  bomb_col, "C4", render::TextAlign::center,
                                  render::text_dropshadow);
            }
            continue;
        }

        // Inferno / Molotov fire outline — 2D convex hull over CInferno m_fireXDelta/YDelta/ZDelta
        if (fire_outline && std::strcmp(cname, "CInferno") == 0) {
            render::Color4u8 fcol = fire_col;
            const sdk::PlayerEntity local_p(eng.get_client_entity(eng.get_local_player()));
            const sdk::PlayerEntity fowner(
                eng.get_client_entity_from_handle(ent.owner_entity_handle(netvars)));
            if (local_p.valid() && fowner.valid() &&
                fowner.team(netvars) == local_p.team(netvars) &&
                fowner.raw() != local_p.raw()) {
                fcol = ui::cfg_color("k409");
            }
            const std::int32_t off_count =
                netvars.get_offset(engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_fireCount"));
            const std::int32_t off_burn = netvars.get_offset(
                engine::fnv1a_str("DT_Inferno"), engine::fnv1a_str("m_bFireIsBurning"));
            const std::int32_t off_dx = netvars.get_offset(engine::fnv1a_str("DT_Inferno"),
                                                           engine::fnv1a_str("m_fireXDelta"));
            const std::int32_t off_dy = netvars.get_offset(engine::fnv1a_str("DT_Inferno"),
                                                           engine::fnv1a_str("m_fireYDelta"));
            const std::int32_t off_dz = netvars.get_offset(engine::fnv1a_str("DT_Inferno"),
                                                           engine::fnv1a_str("m_fireZDelta"));
            bool drew_hull = false;
            if (off_count > 0 && off_burn > 0 && off_dx > 0 && off_dy > 0 && off_dz > 0) {
                const auto* base = reinterpret_cast<const std::uint8_t*>(raw);
                const std::int32_t count =
                    std::clamp(*reinterpret_cast<const std::int32_t*>(base + off_count), 0, 100);
                const auto* burning = reinterpret_cast<const bool*>(base + off_burn);
                const auto* dx = reinterpret_cast<const std::int32_t*>(base + off_dx);
                const auto* dy = reinterpret_cast<const std::int32_t*>(base + off_dy);
                const auto* dz = reinterpret_cast<const std::int32_t*>(base + off_dz);

                std::vector<ui::Point2i> pts;
                pts.reserve(static_cast<std::size_t>(count) * 4);
                static constexpr float kCellR = 48.0f;
                static constexpr float kOffX[4] = {kCellR, -kCellR, 0.0f, 0.0f};
                static constexpr float kOffY[4] = {0.0f, 0.0f, kCellR, -kCellR};
                for (std::int32_t k = 0; k < count; ++k) {
                    if (!burning[k]) {
                        continue;
                    }
                    const float fx = origin.x + static_cast<float>(dx[k]);
                    const float fy = origin.y + static_cast<float>(dy[k]);
                    const float fz = origin.z + static_cast<float>(dz[k]);
                    for (int c = 0; c < 4; ++c) {
                        float sx = 0.0f, sy = 0.0f;
                        if (world_to_screen(w2s, {fx + kOffX[c], fy + kOffY[c], fz}, screen_w,
                                            screen_h, sx, sy)) {
                            pts.push_back(
                                {static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)});
                        }
                    }
                }
                if (pts.size() >= 3) {
                    std::sort(pts.begin(), pts.end(), [](const ui::Point2i& a, const ui::Point2i& b) {
                        return (a.x < b.x) || (a.x == b.x && a.y < b.y);
                    });
                    auto cross = [](const ui::Point2i& o, const ui::Point2i& a,
                                    const ui::Point2i& b) noexcept -> std::int64_t {
                        return static_cast<std::int64_t>(a.x - o.x) * (b.y - o.y) -
                               static_cast<std::int64_t>(a.y - o.y) * (b.x - o.x);
                    };
                    std::vector<ui::Point2i> hull;
                    hull.reserve(pts.size() * 2);
                    for (const auto& p : pts) {
                        while (hull.size() >= 2 &&
                               cross(hull[hull.size() - 2], hull.back(), p) <= 0) {
                            hull.pop_back();
                        }
                        hull.push_back(p);
                    }
                    const std::size_t lower_sz = hull.size() + 1;
                    for (std::size_t k = pts.size(); k-- > 0;) {
                        while (hull.size() >= lower_sz &&
                               cross(hull[hull.size() - 2], hull.back(), pts[k]) <= 0) {
                            hull.pop_back();
                        }
                        hull.push_back(pts[k]);
                    }
                    if (hull.size() >= 3) {
                        for (std::size_t k = 0; k + 1 < hull.size(); ++k) {
                            dl.add_line(hull[k], hull[k + 1], fcol, 1.5f);
                        }
                        drew_hull = true;
                    }
                }
            }
            if (!drew_hull) {
                draw_world_circle(dl, w2s, origin, 130.0f, screen_w, screen_h, fcol, 24);
            }
            continue;
        }

        // Grenade Projectiles
        if (gren_proj && std::strstr(cname, "Projectile") != nullptr) {
            const char* glabel = "GRENADE";
            if (std::strstr(cname, "Smoke")) glabel = "SMOKE";
            else if (std::strstr(cname, "Molotov")) glabel = "MOLOTOV";
            else if (std::strstr(cname, "Decoy")) glabel = "DECOY";
            else if (std::strstr(cname, "BaseCSGrenade")) glabel = "HE / FLASH";
            render::Color4u8 gcol = gren_col;
            const std::int32_t off_th = netvars.get_offset(
                engine::fnv1a_str("DT_BaseCSGrenadeProjectile"), engine::fnv1a_str("m_hThrower"));
            if (off_th > 0) {
                const std::uint32_t th = *reinterpret_cast<const std::uint32_t*>(
                    reinterpret_cast<const std::uint8_t*>(raw) + off_th);
                const sdk::PlayerEntity local_p(eng.get_client_entity(eng.get_local_player()));
                const sdk::PlayerEntity thrower(eng.get_client_entity_from_handle(th));
                if (local_p.valid() && thrower.valid() &&
                    thrower.team(netvars) == local_p.team(netvars) &&
                    thrower.raw() != local_p.raw()) {
                    gcol = ui::cfg_color("k403");
                }
            }
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, origin, screen_w, screen_h, sx, sy)) {
                dl.add_text_small({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)},
                                  gcol, glabel, render::TextAlign::center,
                                  render::text_dropshadow);
            }
            continue;
        }

        // Dropped Defuser
        if (dropped_defuser && std::strcmp(cname, "CEconEntity") == 0 &&
            ent.owner_entity_handle(netvars) == 0xFFFFFFFFu) {
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, origin, screen_w, screen_h, sx, sy)) {
                dl.add_text_small({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)},
                                  def_col, "DEFUSER", render::TextAlign::center,
                                  render::text_dropshadow);
            }
            continue;
        }

        // Dropped Weapons
        if (dropped_wpn_mode != 0 && ent.owner_entity_handle(netvars) == 0xFFFFFFFFu &&
            (std::strstr(cname, "CWeapon") != nullptr || std::strcmp(cname, "CAK47") == 0 ||
             std::strcmp(cname, "CDEagle") == 0)) {
            float sx = 0.0f, sy = 0.0f;
            if (!world_to_screen(w2s, origin, screen_w, screen_h, sx, sy)) {
                continue;
            }
            const sdk::WeaponEntity wpn(raw);
            const std::int16_t def_idx = wpn.item_definition_index(netvars);
            const std::int32_t ix = static_cast<std::int32_t>(sx);
            std::int32_t iy = static_cast<std::int32_t>(sy);

            const render::WeaponIconId icon =
                (dropped_wpn_mode == 2) ? weapon_icon_from_id(def_idx) : render::WeaponIconId::none;
            if (icon != render::WeaponIconId::none) {
                const float icon_pct = std::clamp(ui::cfg_float("k394", 45.0f), 10.0f, 100.0f);
                const float icon_h = 6.0f + (icon_pct / 100.0f) * 14.0f;
                const auto isz = dl.weapon_icon_size(icon, icon_h);
                dl.add_weapon_icon({ix - isz.x / 2, iy - isz.y / 2}, wpn_col, icon, icon_h);
                iy += isz.y / 2 + 2;
            } else {
                dl.add_text_small({ix, iy}, wpn_col, weapon_name_from_id(def_idx),
                                  render::TextAlign::center, render::text_dropshadow);
                iy += 8;
            }

            const std::int32_t clip = wpn.clip1(netvars);
            if (clip >= 0) {
                const std::int32_t max_c = std::max(1, weapon_max_clip(def_idx));
                if (show_ammo_bar) {
                    const float frac =
                        std::clamp(static_cast<float>(clip) / static_cast<float>(max_c), 0.0f, 1.0f);
                    constexpr std::int32_t kW = 28;
                    dl.add_filled_rect({ix - kW / 2 - 1, iy}, {kW + 2, 4}, {0, 0, 0, 180});
                    dl.add_filled_rect({ix - kW / 2, iy + 1},
                                       {static_cast<std::int32_t>(kW * frac), 2}, ammo_bar_col);
                    iy += 6;
                }
                if (show_ammo_txt) {
                    char abuf[16];
                    std::snprintf(abuf, sizeof(abuf), "%d/%d", clip, max_c);
                    dl.add_text_small({ix, iy}, ammo_txt_col, abuf, render::TextAlign::center_x,
                                      render::text_dropshadow);
                }
            }
        }
    }
    // Render cached Grenade Warning trajectories for active thrown projectiles (k402 / k405..k407)
    if (gren_proj || ui::cfg_bool("k405")) {
        const bool danger_warn = ui::cfg_bool("k405");
        const render::Color4u8 danger_col = ui::cfg_color("k406");
        const render::Color4u8 path_col = ui::cfg_color("k407");
        const sdk::PlayerEntity local_p(eng.get_client_entity(eng.get_local_player()));
        const core::Vec3 lpos = local_p.valid() ? local_p.abs_origin() : core::Vec3{};
        std::vector<GrenadeWarningEntry> warn_snap;
        {
            std::scoped_lock lock(g_grenade_mtx);
            warn_snap = g_grenade_warnings;
        }
        for (const auto& gw : warn_snap) {
            const render::Color4u8 line_col =
                danger_warn ? path_col : (gw.is_friendly ? ui::cfg_color("k403") : gren_col);
            ui::Point2i prev{};
            bool has_prev = false;
            for (const auto& pt : gw.points) {
                float sx = 0.0f, sy = 0.0f;
                if (world_to_screen(w2s, pt, screen_w, screen_h, sx, sy)) {
                    const ui::Point2i cur{static_cast<std::int32_t>(sx),
                                          static_cast<std::int32_t>(sy)};
                    if (has_prev) {
                        dl.add_line(prev, cur, line_col, 1.25f);
                    }
                    prev = cur;
                    has_prev = true;
                } else {
                    has_prev = false;
                }
            }
            float ex = 0.0f, ey = 0.0f;
            if (world_to_screen(w2s, gw.end_pos, screen_w, screen_h, ex, ey)) {
                const ui::Point2i ep{static_cast<std::int32_t>(ex), static_cast<std::int32_t>(ey)};
                const float dist = std::sqrt((gw.end_pos.x - lpos.x) * (gw.end_pos.x - lpos.x) +
                                             (gw.end_pos.y - lpos.y) * (gw.end_pos.y - lpos.y) +
                                             (gw.end_pos.z - lpos.z) * (gw.end_pos.z - lpos.z));
                const bool in_danger =
                    danger_warn && (gw.weapon_id == 44 || gw.weapon_id == 46) && dist < 350.0f;
                const render::Color4u8 badge_col = in_danger ? danger_col : line_col;
                dl.add_circle_filled(ep, in_danger ? 8.0f : 4.0f, {0, 0, 0, 190}, 16);
                dl.add_circle_outlined(ep, in_danger ? 8.0f : 4.0f, badge_col, 16, 1.5f);
                if (in_danger) {
                    dl.add_text_bold(ep, badge_col, "!", render::TextAlign::center,
                                     render::text_dropshadow);
                }
            }
        }
    }
}

void render_events_overlay(render::DrawListWrapper& dl, const float* w2s, std::int32_t screen_w,
                           std::int32_t screen_h) noexcept {
    const double t = now_sec();
    const float fw = static_cast<float>(screen_w);
    const float fh = static_cast<float>(screen_h);

    std::scoped_lock lock(g_events_mtx);

    // Bullet Tracers
    g_tracers.erase(
        std::remove_if(g_tracers.begin(), g_tracers.end(),
                       [t](const BulletTracerEntry& e) { return (t - e.created_sec) > e.duration_sec; }),
        g_tracers.end());
    if (w2s) {
        for (const auto& tr : g_tracers) {
            float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
            if (project_world_segment(w2s, tr.start, tr.end, fw, fh, x0, y0, x1, y1)) {
                const float fade =
                    std::clamp(1.0f - static_cast<float>((t - tr.created_sec) / std::max(0.1, tr.duration_sec)),
                               0.0f, 1.0f);
                render::Color4u8 c = tr.color;
                c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * fade);
                dl.add_line({static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0)},
                            {static_cast<std::int32_t>(x1), static_cast<std::int32_t>(y1)}, c,
                            tr.width);
            }
        }
    }

    // Bullet Impacts fallback (k465, used only if VDebugOverlay004 is unavailable)
    g_impacts.erase(
        std::remove_if(g_impacts.begin(), g_impacts.end(),
                       [t](const ImpactEntry& e) { return (t - e.created_sec) > 4.0; }),
        g_impacts.end());
    if (w2s && ui::cfg_bool("k465")) {
        for (const auto& imp : g_impacts) {
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, imp.pos, fw, fh, sx, sy)) {
                const float fade =
                    std::clamp(1.0f - static_cast<float>((t - imp.created_sec) / 4.0), 0.0f, 1.0f);
                render::Color4u8 c = imp.color;
                c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * fade);
                const std::int32_t ix = static_cast<std::int32_t>(sx);
                const std::int32_t iy = static_cast<std::int32_t>(sy);
                dl.add_filled_rect({ix - 2, iy - 2}, {5, 5}, c);
                dl.add_outlined_rect({ix - 2, iy - 2}, {5, 5}, {0, 0, 0, c.a});
            }
        }
    }

    // Particle Explosion on Hit (k478 / k479)
    g_particle_bursts.erase(
        std::remove_if(g_particle_bursts.begin(), g_particle_bursts.end(),
                       [t](const ParticleBurstEntry& e) { return (t - e.created_sec) > 0.65; }),
        g_particle_bursts.end());
    if (w2s && ui::cfg_bool("k478")) {
        for (const auto& pb : g_particle_bursts) {
            const float elapsed = static_cast<float>(t - pb.created_sec);
            const float fade = std::clamp(1.0f - elapsed / 0.65f, 0.0f, 1.0f);
            render::Color4u8 c = pb.color;
            c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * fade);
            for (int p = 0; p < 12; ++p) {
                const float ang = static_cast<float>(p) * (2.0f * kPi / 12.0f);
                const float dist = elapsed * 42.0f;
                const core::Vec3 pt{pb.origin.x + std::cos(ang) * dist,
                                    pb.origin.y + std::sin(ang) * dist,
                                    pb.origin.z + std::sin(ang * 2.0f) * dist * 0.5f -
                                        elapsed * elapsed * 25.0f};
                float sx = 0.0f, sy = 0.0f;
                if (world_to_screen(w2s, pt, fw, fh, sx, sy)) {
                    dl.add_filled_rect(
                        {static_cast<std::int32_t>(sx) - 1, static_cast<std::int32_t>(sy) - 1},
                        {2, 2}, c);
                }
            }
        }
    }

    // Damage Indicators (k477) — primordial.bin sub_4020ED50 timing (2.25s lifetime, cosine fade in/out)
    auto primordial_hit_alpha = [](float elapsed) noexcept -> float {
        if (elapsed <= 0.25f) {
            return (std::cos((1.0f - elapsed / 0.25f) * kPi) + 1.0f) * 0.5f;
        }
        if (elapsed >= 2.0f) {
            const float t_out = std::clamp((elapsed - 2.0f) / 0.25f, 0.0f, 1.0f);
            return (std::cos(t_out * kPi) + 1.0f) * 0.5f;
        }
        return 1.0f;
    };

    g_damages.erase(
        std::remove_if(g_damages.begin(), g_damages.end(),
                       [t](const DamageEntry& e) { return (t - e.created_sec) > 2.25; }),
        g_damages.end());
    if (w2s && ui::cfg_bool("k477")) {
        for (const auto& d : g_damages) {
            const float elapsed = static_cast<float>(t - d.created_sec);
            const core::Vec3 p{d.pos.x, d.pos.y, d.pos.z + 24.0f + elapsed * 18.0f};
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, p, fw, fh, sx, sy)) {
                const float fade = std::clamp(primordial_hit_alpha(elapsed), 0.0f, 1.0f);
                render::Color4u8 c = d.color;
                c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * fade);
                char dbuf[16];
                std::snprintf(dbuf, sizeof(dbuf), "-%d", d.damage);
                dl.add_text_bold({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)}, c,
                                 dbuf, render::TextAlign::center, render::text_dropshadow);
            }
        }
    }

    // Autopeek 3D ground circle & breadcrumb trail
    if (w2s) {
        const movement::AutopeekRenderState ap = movement::get_autopeek_render_state();
        if (ap.active) {
            constexpr int kSegs = 36;
            constexpr float kRadius = 18.0f;
            constexpr float kTwoPi = 6.28318530718f;
            const render::Color4u8 accent = ui::cfg_color("k525");
            const render::Color4u8 ring_col =
                ap.retreating ? render::Color4u8{255, 255, 255, 220}
                              : render::Color4u8{accent.r, accent.g, accent.b, 210};
            const render::Color4u8 fill_col =
                ap.retreating ? render::Color4u8{accent.r, accent.g, accent.b, 95}
                              : render::Color4u8{accent.r, accent.g, accent.b, 55};

            float cx = 0.0f, cy = 0.0f;
            const bool has_center = world_to_screen(
                w2s, {ap.start_origin.x, ap.start_origin.y, ap.start_origin.z + 1.5f}, fw, fh, cx,
                cy);
            const ui::Point2i center_pt{static_cast<std::int32_t>(cx),
                                        static_cast<std::int32_t>(cy)};

            std::vector<ui::Point2i> poly;
            poly.reserve(kSegs);
            for (int i = 0; i < kSegs; ++i) {
                const float a = (kTwoPi * static_cast<float>(i)) / static_cast<float>(kSegs);
                const core::Vec3 wp{ap.start_origin.x + std::cos(a) * kRadius,
                                    ap.start_origin.y + std::sin(a) * kRadius,
                                    ap.start_origin.z + 1.5f};
                float sx = 0.0f, sy = 0.0f;
                if (world_to_screen(w2s, wp, fw, fh, sx, sy)) {
                    poly.push_back({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)});
                }
            }
            if (poly.size() >= 3) {
                for (std::size_t i = 0; i < poly.size(); ++i) {
                    const ui::Point2i& p0 = poly[i];
                    const ui::Point2i& p1 = poly[(i + 1) % poly.size()];
                    if (has_center) {
                        dl.add_triangle_filled(center_pt, p0, p1, fill_col);
                    }
                    dl.add_line(p0, p1, ring_col, 1.5f);
                }
            }

            if (!ap.breadcrumbs.empty()) {
                std::vector<ui::Point2i> trail;
                trail.reserve(ap.breadcrumbs.size() + 1);
                float sx = 0.0f, sy = 0.0f;
                if (world_to_screen(w2s,
                                    {ap.start_origin.x, ap.start_origin.y, ap.start_origin.z + 2.0f},
                                    fw, fh, sx, sy)) {
                    trail.push_back({static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)});
                }
                for (const auto& crumb : ap.breadcrumbs) {
                    if (world_to_screen(w2s, {crumb.x, crumb.y, crumb.z + 2.0f}, fw, fh, sx, sy)) {
                        trail.push_back(
                            {static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy)});
                    }
                }
                const render::Color4u8 trail_col{accent.r, accent.g, accent.b, 160};
                for (std::size_t i = 1; i < trail.size(); ++i) {
                    dl.add_line(trail[i - 1], trail[i], trail_col, 1.25f);
                }
            }
        }
    }

    // Hitmarker (k473: 0=Crosshair, 1=Model) — sub_4020ED50 cosine alpha curve
    const double hm_age = t - g_hitmarker.last_hit_sec;
    if (hm_age >= 0.0 && hm_age < 2.25) {
        const float fade_cross = std::clamp(1.0f - static_cast<float>(hm_age / 0.45), 0.0f, 1.0f);
        const float fade_world = std::clamp(primordial_hit_alpha(static_cast<float>(hm_age)), 0.0f, 1.0f);
        auto draw_cross_x = [&](std::int32_t cx, std::int32_t cy, float alpha) {
            if (alpha <= 0.01f) {
                return;
            }
            render::Color4u8 c = g_hitmarker.color;
            c.a = static_cast<std::uint8_t>(static_cast<float>(c.a) * alpha);
            constexpr std::int32_t kGap = 3;
            constexpr std::int32_t kLen = 7;
            dl.add_line({cx - kLen, cy - kLen}, {cx - kGap, cy - kGap}, c, 1.5f);
            dl.add_line({cx + kGap, cy - kGap}, {cx + kLen, cy - kLen}, c, 1.5f);
            dl.add_line({cx - kLen, cy + kLen}, {cx - kGap, cy + kGap}, c, 1.5f);
            dl.add_line({cx + kGap, cy + kGap}, {cx + kLen, cy + kLen}, c, 1.5f);
        };
        if (ui::cfg_multi("k473", 0)) {
            draw_cross_x(screen_w / 2, screen_h / 2, fade_cross);
        }
        if (w2s && ui::cfg_multi("k473", 1)) {
            float sx = 0.0f, sy = 0.0f;
            if (world_to_screen(w2s, g_hitmarker.world_pos, fw, fh, sx, sy)) {
                draw_cross_x(static_cast<std::int32_t>(sx), static_cast<std::int32_t>(sy), fade_world);
            }
        }
    }
}

// Verbatim primordial.bin VMT shaders (0x4065C350, 0x4065C5E8, 0x4065C750, 0x4065C828)
// and stock CS:GO materials (sub_401F9990 / sub_401F8280).
void ensure_primordial_materials() noexcept {
    if (g_chams_mats.initialized || !g_material_system) {
        return;
    }
    g_chams_mats.initialized = true;

    static constexpr const char* kVmtTexturedFull =
        "\"VertexLitGeneric\"\n"
        "{\n"
        "   \"$basetexture\" \"vgui/white_additive\"\n"
        "   \"$model\" \"1\"\n"
        "   \"$flat\" \"0\"\n"
        "   \"$nocull\" \"1\"\n"
        "   \"$halflambert\" \"1\"\n"
        "   \"$nofog\" \"1\"\n"
        "   \"$ignorez\" \"0\"\n"
        "   \"$znearer\" \"0\"\n"
        "   \"$wireframe\" \"0\"\n"
        "   \"$no_fullbright\" \"1\"\n"
        "   \"$envmap\" \"env_cubemap\"\n"
        "   \"$envmaptint\" \"[1.0 1.0 1.0]\"\n"
        "   \"$phong\" \"1\"\n"
        "   \"$phongexponent\" \"15\"\n"
        "   \"$normalmapalphaenvmask\" \"1\"\n"
        "   \"$basemapalphaphongmask\" \"1\"\n"
        "   \"$phongboost\" \"[1.0 1.0 1.0]\"\n"
        "   \"$phongfresnelranges\" \"[0.5 0.5 1]\"\n"
        "   \"$phongtint\" \"[1.0 1.0 1.0]\"\n"
        "   \"$rimlight\" \"1\"\n"
        "   \"$rimlightexponent\" \"2\"\n"
        "   \"$rimlightboost\" \"1.0\"\n"
        "}\n";

    static constexpr const char* kVmtTexturedSimple =
        "\"VertexLitGeneric\"\n"
        "{\n"
        "   \"$basetexture\" \"vgui/white_additive\"\n"
        "   \"$model\" \"1\"\n"
        "   \"$flat\" \"0\"\n"
        "   \"$nocull\" \"1\"\n"
        "   \"$halflambert\" \"1\"\n"
        "   \"$nofog\" \"1\"\n"
        "   \"$ignorez\" \"0\"\n"
        "   \"$znearer\" \"0\"\n"
        "   \"$wireframe\" \"0\"\n"
        "   \"$no_fullbright\" \"1\"\n"
        "   \"$envmap\" \"env_cubemap\"\n"
        "   \"$envmaptint\" \"[1.0 1.0 1.0]\"\n"
        "}\n";

    static constexpr const char* kVmtGlowOverlay =
        "\"VertexLitGeneric\"\n"
        "{\n"
        "   \"$additive\" \"1\"\n"
        "   \"$envmap\" \"models/effects/cube_white\"\n"
        "   \"$envmaptint\" \"[1 1 1]\"\n"
        "   \"$envmapfresnel\" \"1\"\n"
        "   \"$envmapfresnelminmaxexp\" \"[0 1 2]\"\n"
        "   \"$alpha\" \"1.0\"\n"
        "}\n";

    static constexpr const char* kVmtCloak =
        "\"VertexLitGeneric\"\n"
        "{\n"
        "   \"$alpha\" \"1.0\"\n"
        "   \"$cloakpassenabled\" \"1\"\n"
        "   \"$cloakfactor\" \"0.99\"\n"
        "   \"$refractamount\" \"0.0\"\n"
        "   \"$cloakcolortint\" \"[1.0 1.0 0.0]\"\n"
        "}\n";

    g_chams_mats.textured_full = create_vmt_material("prim_cham_textured_full", kVmtTexturedFull);
    g_chams_mats.textured_simple =
        create_vmt_material("prim_cham_textured_simple", kVmtTexturedSimple);
    g_chams_mats.contour_glow = create_vmt_material("prim_cham_glow_overlay", kVmtGlowOverlay);
    g_chams_mats.cloak = create_vmt_material("prim_cham_cloak", kVmtCloak);

    g_chams_mats.flat = find_material("debug/debugdrawflat", nullptr);
    if (g_chams_mats.flat) mat_inc_ref(g_chams_mats.flat);

    g_chams_mats.glass =
        find_material("models/inventory_items/cologne_prediction/cologne_prediction_glass", nullptr);
    if (g_chams_mats.glass) mat_inc_ref(g_chams_mats.glass);

    g_chams_mats.bubble = find_material("models/inventory_items/trophy_majors/crystal_clear", nullptr);
    if (g_chams_mats.bubble) mat_inc_ref(g_chams_mats.bubble);

    g_chams_mats.chrome = find_material("models/gibs/glass/glass", nullptr);
    if (g_chams_mats.chrome) mat_inc_ref(g_chams_mats.chrome);
}

[[nodiscard]] void* chams_material_for_style(std::size_t style,
                                             bool simple_textured = false) noexcept {
    ensure_primordial_materials();
    void* mat = nullptr;
    switch (style) {
    case 1:
        mat = simple_textured ? g_chams_mats.textured_simple : g_chams_mats.textured_full;
        if (!mat) mat = g_chams_mats.textured_full;
        break;
    case 2: mat = g_chams_mats.flat; break;
    case 3: mat = g_chams_mats.contour_glow; break;
    case 4: mat = g_chams_mats.bubble; break;
    case 5: mat = g_chams_mats.glass; break;
    case 6: mat = g_chams_mats.chrome; break;
    case 7: mat = g_chams_mats.cloak; break;
    default: return nullptr;
    }
    if (!mat) {
        mat = find_material("debug/debugambientcube", "Model textures");
    }
    if (!mat) {
        mat = find_material("debug/debugambientcube", nullptr);
    }
    return mat;
}

void apply_smoke_materials(std::size_t mode) noexcept {
    static constexpr const char* kSmokeMats[] = {
        "particle/vistasmokev1/vistasmokev1_fire",
        "particle/vistasmokev1/vistasmokev1_smokegrenade",
        "particle/vistasmokev1/vistasmokev1_emods",
        "particle/vistasmokev1/vistasmokev1_emods_impactdust",
    };
    const render::Color4u8 smoke_col = ui::cfg_color("k442");
    const std::uint64_t sig =
        (static_cast<std::uint64_t>(mode) << 32) | static_cast<std::uint64_t>(smoke_col.to_imgui_col32());
    static std::uint64_t s_last_sig = 0;
    if (g_reset_world_caches.load(std::memory_order_relaxed)) {
        s_last_sig = 0xFFFFFFFFFFFFFFFFull;
    }
    if (sig == s_last_sig) {
        return;
    }
    s_last_sig = sig;

    for (const char* name : kSmokeMats) {
        void* mat = find_material(name);
        if (!mat) {
            continue;
        }
        mat_set_flag(mat, kMatVarWireframe, mode == 1);
        mat_set_flag(mat, kMatVarNoDraw, mode == 2);
        mat_set_alpha(mat, (mode == 3) ? 0.35f : (smoke_col.a / 255.0f));
        if (mode != 0) {
            mat_set_color(mat, smoke_col.r / 255.0f, smoke_col.g / 255.0f, smoke_col.b / 255.0f);
        } else {
            mat_set_color(mat, 1.0f, 1.0f, 1.0f);
        }
    }
}

[[nodiscard]] bool should_remove_scope() noexcept {
    return ui::cfg_bool("k440") || ui::cfg_index("k469", 0) != 0;
}

void apply_scope_materials(bool remove_scope) noexcept {
    static constexpr const char* kScopeMats[] = {
        "dev/scope_bluroverlay",
        "overlays/scope_lens",
        "sprites/scope_line_blur",
    };
    static int s_last_state = -1;
    if (g_reset_world_caches.load(std::memory_order_relaxed)) {
        s_last_state = -1;
    }
    const int desired = remove_scope ? 1 : 0;
    if (desired == s_last_state) {
        return;
    }
    s_last_state = desired;
    for (const char* name : kScopeMats) {
        if (void* mat = find_material(name)) {
            mat_set_flag(mat, kMatVarNoDraw, remove_scope);
        }
    }
}

void apply_world_modulation() noexcept {
    if (!g_material_system) {
        return;
    }
    const bool mod_world = ui::cfg_bool("k484");
    const render::Color4u8 world_col = ui::cfg_color("k485");
    const bool mod_props = ui::cfg_bool("k486");
    const render::Color4u8 props_col = ui::cfg_color("k487");
    const bool mod_sun = ui::cfg_bool("k488");
    const render::Color4u8 sun_col = ui::cfg_color("k489");
    const bool mod_fire = ui::cfg_bool("k490");
    const render::Color4u8 fire_col = ui::cfg_color("k491");
    const std::size_t sky_mode = ui::cfg_index("k505", 0);
    const render::Color4u8 sky_col = ui::cfg_color("k506");

    // Skybox Changer via engine.dll LoadNamedSky (0x10137780, verified on CS:GO 1.38.8.1)
    static std::size_t s_last_sky_mode = 0;
    if (g_reset_world_caches.load(std::memory_order_relaxed)) {
        s_last_sky_mode = 0;
    }
    if (sky_mode > 0 && g_default_sky_name.empty()) {
        if (const char* orig_sky = cvar_get_string("sv_skyname");
            orig_sky && orig_sky[0] != '\0') {
            g_default_sky_name = orig_sky;
        }
    }
    if (sky_mode != s_last_sky_mode) {
        s_last_sky_mode = sky_mode;
        static constexpr const char* kSkyNames[] = {
            nullptr,                  // 0: Off
            "cs_tibet",               // 1: Tibet
            "cs_baggage_skybox_",     // 2: Baggage
            "italy",                  // 3: Italy
            "jungle",                 // 4: Aztec
            "vertigo",                // 5: Vertigo
            "sky_cs15_daylight01_hdr",// 6: Daylight
            "sky_cs15_daylight02_hdr",// 7: Daylight 2
            "sky_cs15_daylight03_hdr",// 8: Clouds
            "sky_cs15_daylight04_hdr",// 9: Clouds 2
            "sky_csgo_cloudy01",      // 10: Gray
            "sky_day02_05",           // 11: Clear
            "sky_venice",             // 12: Canals
            "sky_cs15_daylight01_hdr",// 13: Cobblestone
            "office",                 // 14: Assault
            "vertigoblue_hdr",        // 15: Clouds Dark
            "sky_csgo_night02",       // 16: Night
            "sky_csgo_night02b",      // 17: Night 2
            "sky_csgo_night_flat",    // 18: Night Flat
            "sky_dust",               // 19: Dusty
            "vietnam",                // 20: Rainy
        };
        if (sky_mode == 0) {
            if (g_sky_overridden && g_load_named_sky && !g_default_sky_name.empty()) {
                g_load_named_sky(g_default_sky_name.c_str());
                g_sky_overridden = false;
            }
        } else if (g_load_named_sky && sky_mode < std::size(kSkyNames) && kSkyNames[sky_mode]) {
            g_load_named_sky(kSkyNames[sky_mode]);
            g_sky_overridden = true;
        }
    }

    static bool s_any_applied = false;
    static std::uint64_t s_last_hash = 0;
    if (g_reset_world_caches.exchange(false, std::memory_order_relaxed)) {
        s_last_hash = 0xFFFFFFFFFFFFFFFFull;
    }
    const bool any_enabled = mod_world || mod_props || mod_sun || mod_fire || (sky_mode != 0);
    if (!any_enabled && !s_any_applied) {
        return;
    }
    std::uint64_t h = (mod_world ? 1ull : 0ull) | (mod_props ? 2ull : 0ull) |
                      (mod_sun ? 4ull : 0ull) | (mod_fire ? 8ull : 0ull) |
                      (static_cast<std::uint64_t>(sky_mode) << 4);
    h ^= static_cast<std::uint64_t>(world_col.to_imgui_col32()) << 10;
    h ^= static_cast<std::uint64_t>(props_col.to_imgui_col32()) << 22;
    h ^= static_cast<std::uint64_t>(sky_col.to_imgui_col32()) << 34;
    h ^= static_cast<std::uint64_t>(sun_col.to_imgui_col32()) << 46;
    h ^= static_cast<std::uint64_t>(fire_col.to_imgui_col32()) << 52;
    if (h == s_last_hash) {
        return;
    }
    s_last_hash = h;
    s_any_applied = any_enabled;

    using FirstFn = std::uint16_t(__thiscall*)(void*);
    using NextFn = std::uint16_t(__thiscall*)(void*, std::uint16_t);
    using InvalidFn = std::uint16_t(__thiscall*)(void*);
    using GetFn = void*(__thiscall*)(void*, std::uint16_t);

    const std::uint16_t invalid = get_vfunc<InvalidFn>(g_material_system, 88)(g_material_system);
    for (std::uint16_t cur = get_vfunc<FirstFn>(g_material_system, 86)(g_material_system);
         cur != invalid;
         cur = get_vfunc<NextFn>(g_material_system, 87)(g_material_system, cur)) {
        void* mat = get_vfunc<GetFn>(g_material_system, 89)(g_material_system, cur);
        if (!mat) {
            continue;
        }
        const char* grp = mat_get_group(mat);
        if (std::strstr(grp, "World textures") != nullptr) {
            if (mod_world) {
                mat_set_color(mat, world_col.r / 255.0f, world_col.g / 255.0f,
                              world_col.b / 255.0f);
            } else {
                mat_set_color(mat, 1.0f, 1.0f, 1.0f);
            }
        } else if (std::strstr(grp, "StaticProp textures") != nullptr) {
            if (mod_props) {
                mat_set_color(mat, props_col.r / 255.0f, props_col.g / 255.0f,
                              props_col.b / 255.0f);
                mat_set_alpha(mat, props_col.a / 255.0f);
            } else {
                mat_set_color(mat, 1.0f, 1.0f, 1.0f);
                mat_set_alpha(mat, 1.0f);
            }
        } else if (std::strstr(grp, "SkyBox textures") != nullptr) {
            if (sky_mode != 0) {
                mat_set_color(mat, sky_col.r / 255.0f, sky_col.g / 255.0f, sky_col.b / 255.0f);
            } else {
                mat_set_color(mat, 1.0f, 1.0f, 1.0f);
            }
        } else if (std::strstr(grp, "Particle textures") != nullptr) {
            using GetNameFn = const char*(__thiscall*)(void*);
            const char* mname = get_vfunc<GetNameFn>(mat, 0)(mat);
            if (mname && (std::strstr(mname, "fire") != nullptr ||
                          std::strstr(mname, "molotov") != nullptr)) {
                if (mod_fire) {
                    mat_set_color(mat, fire_col.r / 255.0f, fire_col.g / 255.0f,
                                  fire_col.b / 255.0f);
                } else {
                    mat_set_color(mat, 1.0f, 1.0f, 1.0f);
                }
            } else if (mname && std::strstr(mname, "sun") != nullptr) {
                if (mod_sun) {
                    mat_set_color(mat, sun_col.r / 255.0f, sun_col.g / 255.0f, sun_col.b / 255.0f);
                } else {
                    mat_set_color(mat, 1.0f, 1.0f, 1.0f);
                }
            }
        }
    }
}

void* resolve_tonemap_controller(const engine::EngineClient& eng,
                                 const engine::NetvarManager& netvars,
                                 std::int32_t& out_idx) noexcept {
    if (g_tonemap_backup.entity && g_tonemap_backup.ent_idx >= 0 &&
        eng.get_client_entity(g_tonemap_backup.ent_idx) == g_tonemap_backup.entity) {
        const sdk::PlayerEntity cached(g_tonemap_backup.entity);
        const engine::ClientClass* cc = cached.client_class();
        if (cc && cc->network_name && std::strcmp(cc->network_name, "CEnvTonemapController") == 0) {
            out_idx = g_tonemap_backup.ent_idx;
            return g_tonemap_backup.entity;
        }
    }

    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    if (local.valid()) {
        const std::int32_t off_tm = netvars.get_offset(
            engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_hTonemapController"));
        if (off_tm > 0) {
            const auto handle = *reinterpret_cast<const std::uint32_t*>(
                reinterpret_cast<const std::uint8_t*>(local.raw()) + off_tm);
            if (handle != 0xFFFFFFFFu) {
                if (void* raw = eng.get_client_entity_from_handle(handle)) {
                    const sdk::PlayerEntity ent(raw);
                    const engine::ClientClass* cc = ent.client_class();
                    if (cc && cc->network_name &&
                        std::strcmp(cc->network_name, "CEnvTonemapController") == 0) {
                        out_idx = static_cast<std::int32_t>(handle & 0xFFFu);
                        return raw;
                    }
                }
            }
        }
    }

    const std::int32_t highest = std::clamp(eng.get_highest_entity_index(), 1, 2048);
    for (std::int32_t i = 1; i <= highest; ++i) {
        void* raw = eng.get_client_entity(i);
        if (!raw) {
            continue;
        }
        const sdk::PlayerEntity ent(raw);
        const engine::ClientClass* cc = ent.client_class();
        if (cc && cc->network_name &&
            std::strcmp(cc->network_name, "CEnvTonemapController") == 0) {
            out_idx = i;
            return raw;
        }
    }
    out_idx = -1;
    return nullptr;
}

void restore_tonemap_controller(const engine::EngineClient& eng,
                                const engine::NetvarManager& netvars, bool restore_bloom,
                                bool restore_exp) noexcept {
    if (!g_tonemap_backup.has_backup || !g_tonemap_backup.entity || g_tonemap_backup.ent_idx < 0 ||
        eng.get_client_entity(g_tonemap_backup.ent_idx) != g_tonemap_backup.entity) {
        return;
    }
    const sdk::PlayerEntity ent(g_tonemap_backup.entity);
    const engine::ClientClass* cc = ent.client_class();
    if (!cc || !cc->network_name ||
        std::strcmp(cc->network_name, "CEnvTonemapController") != 0) {
        g_tonemap_backup = {};
        return;
    }

    auto* base = reinterpret_cast<std::uint8_t*>(g_tonemap_backup.entity);
    if (restore_bloom) {
        const std::int32_t off_ub = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"), engine::fnv1a_str("m_bUseCustomBloomScale"));
        const std::int32_t off_bs = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"), engine::fnv1a_str("m_flCustomBloomScale"));
        const std::int32_t off_bsmin = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"),
            engine::fnv1a_str("m_flCustomBloomScaleMinimum"));
        if (off_ub > 0) {
            base[off_ub] = g_tonemap_backup.use_bloom;
        }
        if (off_bs > 0) {
            *reinterpret_cast<float*>(base + off_bs) = g_tonemap_backup.bloom_scale;
        }
        if (off_bsmin > 0) {
            *reinterpret_cast<float*>(base + off_bsmin) = g_tonemap_backup.bloom_scale_min;
        }
    }
    if (restore_exp) {
        const std::int32_t off_umin = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"),
            engine::fnv1a_str("m_bUseCustomAutoExposureMin"));
        const std::int32_t off_umax = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"),
            engine::fnv1a_str("m_bUseCustomAutoExposureMax"));
        const std::int32_t off_min = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"),
            engine::fnv1a_str("m_flCustomAutoExposureMin"));
        const std::int32_t off_max = netvars.get_offset(
            engine::fnv1a_str("DT_EnvTonemapController"),
            engine::fnv1a_str("m_flCustomAutoExposureMax"));
        if (off_umin > 0) {
            base[off_umin] = g_tonemap_backup.use_min;
        }
        if (off_umax > 0) {
            base[off_umax] = g_tonemap_backup.use_max;
        }
        if (off_min > 0) {
            *reinterpret_cast<float*>(base + off_min) = g_tonemap_backup.min_exp;
        }
        if (off_max > 0) {
            *reinterpret_cast<float*>(base + off_max) = g_tonemap_backup.max_exp;
        }
    }
}

void apply_tonemap_modulation(bool mod_bloom, float bloom_pct, bool mod_exp,
                              float exp_pct) noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game()) {
        return;
    }

    const float bloom_scale = (bloom_pct / 100.0f) * 10.0f;
    const float exp_scale = (exp_pct <= 50.0f)
                                ? std::clamp(0.1f + (exp_pct / 50.0f) * 0.9f, 0.1f, 3.0f)
                                : std::clamp(1.0f + ((exp_pct - 50.0f) / 50.0f) * 2.0f, 0.1f, 3.0f);

    if (mod_bloom) {
        const float target_scalar =
            (bloom_pct <= 0.5f) ? 0.0f : std::max(0.1f, bloom_pct / 25.0f);
        if (cvar_get_int("mat_postprocess_enable", 1) != 1) {
            cvar_set_int("mat_postprocess_enable", 1);
        }
        if (cvar_get_int("mat_disable_bloom", 0) != 0) {
            cvar_set_int("mat_disable_bloom", 0);
        }
        if (cvar_get_int("mat_force_bloom", 0) != 1) {
            cvar_set_int("mat_force_bloom", 1);
        }
        if (std::fabs(cvar_get_float("mat_bloom_scalefactor_scalar", -1.0f) - target_scalar) > 0.01f) {
            cvar_set_float("mat_bloom_scalefactor_scalar", target_scalar);
        }
        if (std::fabs(cvar_get_float("mat_bloomscale", -1.0f) - bloom_scale) > 0.01f) {
            cvar_set_float("mat_bloomscale", bloom_scale);
        }
    } else if (g_tonemap_bloom_active) {
        cvar_set_int("mat_postprocess_enable", ui::cfg_bool("k450") ? 0 : 1);
        cvar_set_int("mat_force_bloom", 0);
        cvar_set_float("mat_bloom_scalefactor_scalar", 1.0f);
        cvar_set_float("mat_bloomscale", 1.0f);
    }

    if (mod_exp || g_tonemap_exp_active) {
        const float target_exp_min = mod_exp ? exp_scale : 0.5f;
        const float target_exp_max = mod_exp ? exp_scale : 2.0f;
        if (std::fabs(cvar_get_float("mat_autoexposure_min", -1.0f) - target_exp_min) > 0.01f) {
            cvar_set_float("mat_autoexposure_min", target_exp_min);
        }
        if (std::fabs(cvar_get_float("mat_autoexposure_max", -1.0f) - target_exp_max) > 0.01f) {
            cvar_set_float("mat_autoexposure_max", target_exp_max);
        }
    }

    if (mod_bloom || mod_exp) {
        std::int32_t tm_idx = -1;
        if (void* raw = resolve_tonemap_controller(eng, netvars, tm_idx)) {
            const std::int32_t off_umin = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_bUseCustomAutoExposureMin"));
            const std::int32_t off_umax = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_bUseCustomAutoExposureMax"));
            const std::int32_t off_ub = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_bUseCustomBloomScale"));
            const std::int32_t off_min = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_flCustomAutoExposureMin"));
            const std::int32_t off_max = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_flCustomAutoExposureMax"));
            const std::int32_t off_bs = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_flCustomBloomScale"));
            const std::int32_t off_bsmin = netvars.get_offset(
                engine::fnv1a_str("DT_EnvTonemapController"),
                engine::fnv1a_str("m_flCustomBloomScaleMinimum"));

            auto* base = reinterpret_cast<std::uint8_t*>(raw);
            if (!g_tonemap_backup.has_backup || g_tonemap_backup.entity != raw) {
                g_tonemap_backup = {};
                g_tonemap_backup.entity = raw;
                g_tonemap_backup.ent_idx = tm_idx;
                g_tonemap_backup.has_backup = true;
                if (off_umin > 0) g_tonemap_backup.use_min = base[off_umin];
                if (off_umax > 0) g_tonemap_backup.use_max = base[off_umax];
                if (off_ub > 0) g_tonemap_backup.use_bloom = base[off_ub];
                if (off_min > 0) g_tonemap_backup.min_exp = *reinterpret_cast<float*>(base + off_min);
                if (off_max > 0) g_tonemap_backup.max_exp = *reinterpret_cast<float*>(base + off_max);
                if (off_bs > 0) g_tonemap_backup.bloom_scale = *reinterpret_cast<float*>(base + off_bs);
                if (off_bsmin > 0) {
                    g_tonemap_backup.bloom_scale_min = *reinterpret_cast<float*>(base + off_bsmin);
                }
            }

            if (mod_bloom) {
                if (off_ub > 0) base[off_ub] = 1;
                if (off_bs > 0) *reinterpret_cast<float*>(base + off_bs) = bloom_scale;
                if (off_bsmin > 0) *reinterpret_cast<float*>(base + off_bsmin) = bloom_scale;
            } else if (g_tonemap_bloom_active) {
                restore_tonemap_controller(eng, netvars, true, false);
            }

            if (mod_exp) {
                if (off_umin > 0) base[off_umin] = 1;
                if (off_umax > 0) base[off_umax] = 1;
                if (off_min > 0) *reinterpret_cast<float*>(base + off_min) = exp_scale;
                if (off_max > 0) *reinterpret_cast<float*>(base + off_max) = exp_scale;
            } else if (g_tonemap_exp_active) {
                restore_tonemap_controller(eng, netvars, false, true);
            }
        }
    } else if (g_tonemap_bloom_active || g_tonemap_exp_active) {
        restore_tonemap_controller(eng, netvars, g_tonemap_bloom_active, g_tonemap_exp_active);
    }

    g_tonemap_bloom_active = mod_bloom;
    g_tonemap_exp_active = mod_exp;
}

void apply_tonemap_from_config() noexcept {
    const bool mod_bloom = ui::cfg_bool("k499");
    const float bloom_pct = std::clamp(ui::cfg_float("k500", 50.0f), 0.0f, 100.0f);
    const float exp_pct = std::clamp(ui::cfg_float("k501", 50.0f), 0.0f, 100.0f);
    const bool mod_exp = std::fabs(exp_pct - 50.0f) > 0.5f;
    apply_tonemap_modulation(mod_bloom, bloom_pct, mod_exp, exp_pct);
}

void apply_world_cvars() noexcept {
    // Postprocessing (k450); Modulate Bloom (k499) requires EnginePost enabled.
    const bool no_postproc = ui::cfg_bool("k450");
    if (!ui::cfg_bool("k499")) {
        const std::int32_t target_pp = no_postproc ? 0 : 1;
        if (cvar_get_int("mat_postprocess_enable", 1) != target_pp) {
            cvar_set_int("mat_postprocess_enable", target_pp);
        }
    }

    // Fog removal (k451) & Modulate Fog (k495..k498)
    const bool no_fog = ui::cfg_bool("k451");
    const bool mod_fog = ui::cfg_bool("k495");
    static bool s_fog_touched = false;
    if (no_fog || mod_fog || s_fog_touched) {
        const render::Color4u8 fog_col = ui::cfg_color("k496");
        const float fog_dist = ui::cfg_float("k497", 50.0f);
        const float fog_dens = ui::cfg_float("k498", 50.0f);
        static std::uint64_t s_fog_sig = 0xFFFFFFFFFFFFFFFFull;
        const std::uint64_t fog_sig =
            (no_fog ? 1ull : 0ull) | (mod_fog ? 2ull : 0ull) |
            (static_cast<std::uint64_t>(fog_col.to_imgui_col32()) << 4) |
            (static_cast<std::uint64_t>(static_cast<int>(fog_dist)) << 36) |
            (static_cast<std::uint64_t>(static_cast<int>(fog_dens)) << 48);
        if (fog_sig != s_fog_sig) {
            s_fog_sig = fog_sig;
            if (no_fog) {
                cvar_set_int("fog_override", 1);
                cvar_set_int("fog_enable", 0);
                s_fog_touched = true;
            } else if (mod_fog) {
                cvar_set_int("fog_override", 1);
                cvar_set_int("fog_enable", 1);
                char cbuf[32];
                std::snprintf(cbuf, sizeof(cbuf), "%d %d %d", fog_col.r, fog_col.g, fog_col.b);
                cvar_set_string("fog_color", cbuf);
                cvar_set_float("fog_start", 0.0f);
                cvar_set_float("fog_end", std::max(100.0f, fog_dist * 40.0f));
                cvar_set_float("fog_maxdensity", std::clamp(fog_dens / 100.0f, 0.0f, 1.0f));
                s_fog_touched = true;
            } else {
                cvar_set_int("fog_override", 0);
                cvar_set_int("fog_enable", 1);
                s_fog_touched = false;
            }
        }
    }

    // Ambient Light (k492..k494)
    static bool s_amb_touched = false;
    const bool mod_amb = ui::cfg_bool("k492");
    if (mod_amb || s_amb_touched) {
        static std::uint64_t s_amb_sig = 0xFFFFFFFFFFFFFFFFull;
        const render::Color4u8 amb_col = ui::cfg_color("k493");
        const float amb_int = ui::cfg_float("k494", 100.0f) / 100.0f;
        const std::uint64_t amb_sig =
            (mod_amb ? 1ull : 0ull) | (static_cast<std::uint64_t>(amb_col.to_imgui_col32()) << 2) |
            (static_cast<std::uint64_t>(static_cast<int>(amb_int * 100.0f)) << 34);
        if (amb_sig != s_amb_sig) {
            s_amb_sig = amb_sig;
            if (mod_amb) {
                cvar_set_float("mat_ambient_light_r", (amb_col.r / 255.0f) * amb_int);
                cvar_set_float("mat_ambient_light_g", (amb_col.g / 255.0f) * amb_int);
                cvar_set_float("mat_ambient_light_b", (amb_col.b / 255.0f) * amb_int);
                s_amb_touched = true;
            } else {
                cvar_set_float("mat_ambient_light_r", 0.0f);
                cvar_set_float("mat_ambient_light_g", 0.0f);
                cvar_set_float("mat_ambient_light_b", 0.0f);
                s_amb_touched = false;
            }
        }
    }

    // Full Bright (k502), Sunset (k503), Bloom (k499/k500)
    static bool s_fb = false, s_sun = false;
    const bool fb = ui::cfg_bool("k502");
    if (fb != s_fb) {
        cvar_set_int("mat_fullbright", fb ? 1 : 0);
        s_fb = fb;
    }
    const bool sun = ui::cfg_bool("k503");
    if (sun != s_sun) {
        cvar_set_int("cl_csm_rot_override", sun ? 1 : 0);
        cvar_set_int("cl_csm_rot_x", sun ? 10 : 50);
        cvar_set_int("cl_csm_rot_y", sun ? 180 : 43);
        s_sun = sun;
    }

    apply_tonemap_from_config();

    // Preserve Killfeed (k468)
    static bool s_preserve_kf = false;
    const bool preserve_kf = ui::cfg_bool("k468");
    if (preserve_kf != s_preserve_kf) {
        cvar_set_float("hud_deathnotice_time", preserve_kf ? 60.0f : 6.0f);
        s_preserve_kf = preserve_kf;
    }

    // Force Viewmodel In Scope (k417)
    static bool s_force_vm_scope = false;
    const bool force_vm_scope = ui::cfg_bool("k417");
    if (force_vm_scope != s_force_vm_scope) {
        cvar_set_int("r_drawviewmodel", 1);
        s_force_vm_scope = force_vm_scope;
    }

    // Removals: Bob & Sway (k444), Decals (k447), Blood (k448), Ragdolls (k449), Force Crosshair (k508)
    static bool s_bob = false, s_decals = false, s_blood = false, s_rag = false, s_fcross = false;
    const bool no_bob = ui::cfg_bool("k444");
    if (no_bob != s_bob) {
        cvar_set_float("cl_bob_lower_amt", no_bob ? 0.0f : 21.0f);
        cvar_set_float("cl_bobamt_lat", no_bob ? 0.0f : 0.4f);
        cvar_set_float("cl_bobamt_vert", no_bob ? 0.0f : 0.25f);
        s_bob = no_bob;
    }
    const bool no_decals = ui::cfg_bool("k447");
    if (no_decals != s_decals) {
        cvar_set_int("r_decals", no_decals ? 0 : 2048);
        s_decals = no_decals;
    }
    const bool no_blood = ui::cfg_bool("k448");
    if (no_blood != s_blood) {
        cvar_set_int("violence_hblood", no_blood ? 0 : 1);
        s_blood = no_blood;
    }
    const bool no_rag = ui::cfg_bool("k449");
    if (no_rag != s_rag) {
        cvar_set_int("cl_ragdoll_physics_enable", no_rag ? 0 : 1);
        s_rag = no_rag;
    }
    const bool force_cross = ui::cfg_bool("k508");
    if (force_cross != s_fcross) {
        cvar_set_int("weapon_debug_spread_show", force_cross ? 3 : 0);
        s_fcross = force_cross;
    }

    // Aspect Ratio (k418), Viewmodel Offsets (k413..k415)
    static float s_ar = 0.0f, s_vx = 0.0f, s_vy = 0.0f, s_vz = 0.0f;
    const float ar = ui::cfg_float("k418", 0.0f);
    if (std::fabs(ar - s_ar) > 0.01f) {
        cvar_set_float("r_aspectratio", ar / 100.0f);
        s_ar = ar;
    }
    const float vx = ui::cfg_float("k413", 0.0f);
    const float vy = ui::cfg_float("k414", 0.0f);
    const float vz = ui::cfg_float("k415", 0.0f);
    if (std::fabs(vx - s_vx) > 0.01f) {
        cvar_set_float("viewmodel_offset_x", std::clamp(2.5f + vx, -10.0f, 10.0f));
        s_vx = vx;
    }
    if (std::fabs(vy - s_vy) > 0.01f) {
        cvar_set_float("viewmodel_offset_y", std::clamp(0.0f + vy, -10.0f, 10.0f));
        s_vy = vy;
    }
    if (std::fabs(vz - s_vz) > 0.01f) {
        cvar_set_float("viewmodel_offset_z", std::clamp(-1.5f + vz, -10.0f, 10.0f));
        s_vz = vz;
    }
}

void call_thirdperson_switch(sdk::PlayerEntity local, bool thirdperson) noexcept {
    if (!local.valid() || local.dormant()) {
        return;
    }
    void** vtable = *reinterpret_cast<void***>(local.raw());
    if (!vtable || !vtable[312]) {
        return;
    }
    // C_CSPlayer::ThirdPersonSwitch (client.dll 0x103E0E40, vtable[312]):
    // updates UpdateVisibility() and active weapon/viewmodel visibility immediately.
    using ThirdPersonSwitchFn = void(__thiscall*)(void*, int);
    reinterpret_cast<ThirdPersonSwitchFn>(vtable[312])(local.raw(), thirdperson ? 1 : 0);
}

float compute_thirdperson_distance(sdk::PlayerEntity local, const core::Vec3& ang,
                                   const core::Vec3& eye) noexcept {
    const float dist = std::clamp(ui::cfg_float("k424", 120.0f), 30.0f, 250.0f);
    if (!g_engine_trace) {
        return dist;
    }
    using TraceRayFn = void(__thiscall*)(void*, const TraceRayDesc&, std::uint32_t, ITraceFilter*,
                                         GameTrace*);
    void** tvt = *reinterpret_cast<void***>(g_engine_trace);
    if (!tvt || !tvt[5]) {
        return dist;
    }
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    void* active_weapon =
        eng.get_client_entity_from_handle(local.active_weapon_handle(netvars));
    const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);

    const core::Vec3 fwd = angle_to_forward(ang);
    const core::Vec3 cam{eye.x - fwd.x * dist, eye.y - fwd.y * dist, eye.z - fwd.z * dist};
    TraceRayDesc ray{};
    ray.init_hull(eye, cam, {-9.0f, -9.0f, -9.0f}, {9.0f, 9.0f, 9.0f});
    ThirdpersonTraceFilter filter(local.raw(), active_weapon, max_clients);
    GameTrace tr{};
    reinterpret_cast<TraceRayFn>(tvt[5])(g_engine_trace, ray, 0x200400Bu, &filter, &tr);
    if (!tr.startsolid && !tr.allsolid && tr.fraction < 1.0f) {
        return std::max(28.0f, dist * tr.fraction - 2.0f);
    }
    return dist;
}

void sync_thirdperson_cinput(const engine::EngineClient& eng,
                             const engine::NetvarManager& netvars) noexcept {
    static bool s_prev_tp = false;
    static bool s_lag_zeroed = false;
    if (!g_cinput || !eng.is_in_game()) {
        s_prev_tp = false;
        return;
    }

    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    const bool alive = local.valid() && local.health(netvars) > 0;
    const bool tp = alive && ui::cfg_key_active("k423");

    auto* raw_in = reinterpret_cast<std::uint8_t*>(g_cinput);
    const bool prev_in_tp = *reinterpret_cast<bool*>(raw_in + 0xA9);

    if (tp) {
        if (!s_lag_zeroed) {
            cvar_set_float("cam_ideallag", 0.0f);
            s_lag_zeroed = true;
        }
        core::Vec3 ang{};
        eng.get_view_angles(ang);
        const core::Vec3 orig = local.abs_origin();
        const core::Vec3 voff = local.view_offset(netvars);
        const core::Vec3 eye{
            orig.x + voff.x,
            orig.y + voff.y,
            engine::exploits::is_fakeducking() ? (orig.z + 64.0f) : (orig.z + voff.z),
        };
        const float dist = compute_thirdperson_distance(local, ang, eye);

        *reinterpret_cast<bool*>(raw_in + 0xA9) = true;
        *reinterpret_cast<core::Vec3*>(raw_in + 0xAC) = {ang.x, ang.y, dist};

        if (!s_prev_tp || !prev_in_tp) {
            call_thirdperson_switch(local, true);
        }
    } else {
        if (s_prev_tp || prev_in_tp) {
            *reinterpret_cast<bool*>(raw_in + 0xA9) = false;
            *reinterpret_cast<core::Vec3*>(raw_in + 0xAC) = {};
            call_thirdperson_switch(local, false);
        }
        if (s_lag_zeroed) {
            cvar_set_float("cam_ideallag", 4.0f);
            s_lag_zeroed = false;
        }
    }
    s_prev_tp = tp;
}

} // namespace

void initialize(void* base_client) noexcept {
    g_cvar = engine::get_interface("vstdlib.dll", "VEngineCvar007");
    g_material_system = engine::get_interface("materialsystem.dll", "VMaterialSystem080");
    g_render_view = engine::get_interface("engine.dll", "VEngineRenderView014");
    g_model_info = engine::get_interface("engine.dll", "VModelInfoClient004");
    g_surface = engine::get_interface("vguimatsurface.dll", "VGUI_Surface031");
    g_engine_trace = engine::get_interface("engine.dll", "EngineTraceClient004");
    g_event_manager = engine::get_interface("engine.dll", "GAMEEVENTSMANAGER002");
    g_debug_overlay = engine::get_interface("engine.dll", "VDebugOverlay004");
    g_cinput = resolve_cinput(base_client);

    // Register proper IGameEventListener2 for server-sent events (bullet_impact, player_hurt)
    // Verified against engine.dll 1.38.8.1 CGameEventManager::AddListener (vtable[3], 0x10212BE0).
    if (g_event_manager) {
        using AddListenerFn = bool(__thiscall*)(void*, IGameEventListener2*, const char*, bool);
        void** evt_vt = *reinterpret_cast<void***>(g_event_manager);
        if (evt_vt && evt_vt[3]) {
            auto add_listener = reinterpret_cast<AddListenerFn>(evt_vt[3]);
            add_listener(g_event_manager, &g_event_listener, "bullet_impact", false);
            add_listener(g_event_manager, &g_event_listener, "player_hurt", false);
            add_listener(g_event_manager, &g_event_listener, "item_purchase", false);
        }
    }

    // Verified against CS:GO 1.38.8.1 client.dll:
    // IViewRenderBeams (0x38B8B9 -> 0xDF98A0, unique),
    // CGlowObjectManager (0x2C8F66), KeyValues(name, kv_sys, case_sens) ctor (0x999940, unique),
    // KeyValues::LoadFromBuffer (0x99BCF0, unique).
    if (const std::uintptr_t beams_sig =
            engine::find_pattern("client.dll", "B9 ? ? ? ? A1 ? ? ? ? FF 10 A1 ? ? ? ? B9");
        beams_sig != 0) {
        g_view_render_beams = *reinterpret_cast<void* const*>(beams_sig + 1);
    }
    if (const std::uintptr_t glow_sig =
            engine::find_pattern("client.dll", "0F 11 05 ? ? ? ? 83 C8 01");
        glow_sig != 0) {
        g_glow_manager = *reinterpret_cast<GlowObjectManager* const*>(glow_sig + 3);
    }
    if (const std::uintptr_t kv_ctor = engine::find_pattern(
            "client.dll", "55 8B EC 56 8B F1 33 C0 8B 4D 0C 81 26 00 00 00 FF");
        kv_ctor != 0) {
        g_kv_ctor = reinterpret_cast<KeyValuesCtorFn>(kv_ctor);
    }
    if (const std::uintptr_t kv_load = engine::find_pattern(
            "client.dll", "55 8B EC 83 E4 F8 83 EC 34 53 8B 5D 0C 89");
        kv_load != 0) {
        g_kv_load_from_buffer = reinterpret_cast<KeyValuesLoadFromBufferFn>(kv_load);
    }
    if (const std::uintptr_t load_sky = engine::find_pattern(
            "engine.dll", "55 8B EC 81 EC ? ? ? ? 56 57 8B F9 C7 45");
        load_sky != 0) {
        g_load_named_sky = reinterpret_cast<LoadNamedSkyFn>(load_sky);
    }

    // Cache CPrecipitation ClientClass for real 3D world weather (Rain/Snow)
    g_precip_class = nullptr;
    if (base_client) {
        void** cvt = *reinterpret_cast<void***>(base_client);
        if (cvt && cvt[8]) {
            using GetAllClassesFn = const engine::ClientClass*(__thiscall*)(void*);
            for (const engine::ClientClass* cc =
                     reinterpret_cast<GetAllClassesFn>(cvt[8])(base_client);
                 cc != nullptr; cc = cc->next) {
                if (cc->network_name && std::strcmp(cc->network_name, "CPrecipitation") == 0) {
                    g_precip_class = cc;
                    break;
                }
            }
        }
    }

    // Scan primordial/hitsounds/*.wav (1:1 primordial.bin sub_4020D0B0).
    g_custom_hitsounds.clear();
    std::error_code ec;
    const std::filesystem::path hs_dir("primordial/hitsounds");
    if (std::filesystem::exists(hs_dir, ec) && std::filesystem::is_directory(hs_dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(hs_dir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".wav") {
                g_custom_hitsounds.push_back(entry.path().string());
            }
        }
    }
}

void clear_runtime_caches() noexcept {
    {
        std::scoped_lock lock(g_w2s_mtx);
        g_has_cached_w2s = false;
        g_esp_snapshot.valid = false;
        g_esp_build_snap.valid = false;
        g_esp_render_snap.valid = false;
        for (auto& p : g_esp_snapshot.players) p.valid = false;
        for (auto& p : g_esp_build_snap.players) p.valid = false;
        for (auto& p : g_esp_render_snap.players) p.valid = false;
    }
    {
        std::scoped_lock lock(g_grenade_mtx);
        g_grenade_cache.valid = false;
        g_grenade_warnings.clear();
    }
    {
        std::scoped_lock lock(g_crosshair_mtx);
        g_crosshair_cache = {};
    }
    {
        std::scoped_lock lock(g_events_mtx);
        g_tracers.clear();
        g_impacts.clear();
        g_damages.clear();
        g_particle_bursts.clear();
        g_hit_models.clear();
    }
    g_last_client_impact_count = 0;
    g_last_client_impact_player = nullptr;
    g_default_sky_name.clear();
    g_sky_overridden = false;
    g_tonemap_backup = {};
    g_tonemap_bloom_active = false;
    g_tonemap_exp_active = false;
    g_esp_anim_dirty.store(true, std::memory_order_relaxed);
    g_reset_world_caches.store(true, std::memory_order_relaxed);
    g_in_post_screen_effects.store(false, std::memory_order_release);
    // On disconnect/map shutdown CS:GO frees client entities itself; only drop our pointer
    destroy_weather_entity(false);
}

void shutdown() noexcept {
    if (g_event_manager) {
        using RemoveListenerFn = void(__thiscall*)(void*, IGameEventListener2*);
        void** evt_vt = *reinterpret_cast<void***>(g_event_manager);
        if (evt_vt && evt_vt[5]) {
            reinterpret_cast<RemoveListenerFn>(evt_vt[5])(g_event_manager, &g_event_listener);
        }
        g_event_manager = nullptr;
    }
    {
        std::scoped_lock wlock(g_wav_mtx);
        PlaySoundA(nullptr, nullptr, 0);
        g_scaled_wav_buf.clear();
    }
    if (g_precip_networkable) {
        const auto& eng = engine::get_engine();
        const bool can_release =
            eng.is_in_game() && g_precip_entity && g_precip_slot >= 0 &&
            eng.get_client_entity(g_precip_slot) == g_precip_entity;
        destroy_weather_entity(can_release, true);
    }
    if (g_sky_overridden && g_load_named_sky && !g_default_sky_name.empty() &&
        engine::get_engine().is_in_game()) {
        g_load_named_sky(g_default_sky_name.c_str());
    }
    if ((g_tonemap_bloom_active || g_tonemap_exp_active) && engine::get_engine().is_in_game()) {
        restore_tonemap_controller(engine::get_engine(), engine::get_netvars(),
                                   g_tonemap_bloom_active, g_tonemap_exp_active);
    }
    clear_runtime_caches();
    ui::clear_info_logs();
    apply_smoke_materials(0);
    apply_scope_materials(false);
    cvar_set_int("mat_postprocess_enable", 1);
    cvar_set_int("mat_force_bloom", 0);
    cvar_set_float("mat_bloomscale", 1.0f);
    cvar_set_float("mat_bloom_scalefactor_scalar", 1.0f);
    cvar_set_float("mat_autoexposure_min", 0.5f);
    cvar_set_float("mat_autoexposure_max", 2.0f);
    cvar_set_int("fog_override", 0);
    cvar_set_int("fog_enable", 1);
    cvar_set_int("mat_fullbright", 0);
    cvar_set_float("hud_deathnotice_time", 6.0f);
    cvar_set_int("cl_righthand", 1);
    cvar_set_int("cl_csm_rot_override", 0);
    cvar_set_int("weapon_debug_spread_show", 0);
    cvar_set_float("mat_ambient_light_r", 0.0f);
    cvar_set_float("mat_ambient_light_g", 0.0f);
    cvar_set_float("mat_ambient_light_b", 0.0f);
    cvar_set_float("r_aspectratio", 0.0f);
    cvar_set_float("cam_ideallag", 4.0f);
    if (g_cinput) {
        *reinterpret_cast<bool*>(reinterpret_cast<std::uint8_t*>(g_cinput) + 0xA9) = false;
        *reinterpret_cast<core::Vec3*>(reinterpret_cast<std::uint8_t*>(g_cinput) + 0xAC) = {};
    }
}

void set_backtrack_query(BacktrackQueryFn fn) noexcept {
    g_backtrack_query.store(fn, std::memory_order_release);
}

bool should_skip_panel(const char* panel_name) noexcept {
    if (!panel_name || !should_remove_scope()) {
        return false;
    }
    return std::strcmp(panel_name, "HudZoom") == 0 || std::strcmp(panel_name, "HudScope") == 0;
}

void update_spectators() noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game()) {
        ui::set_spectators({});
        return;
    }
    const std::int32_t local_idx = eng.get_local_player();
    void* local_raw = eng.get_client_entity(local_idx);
    if (!local_raw) {
        ui::set_spectators({});
        return;
    }

    const sdk::PlayerEntity local(local_raw);
    void* observed_raw = local_raw;
    if (local.health(netvars) <= 0) {
        if (void* target =
                eng.get_client_entity_from_handle(local.observer_target_handle(netvars))) {
            observed_raw = target;
        }
    }

    std::vector<std::string> specs;
    const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);
    for (std::int32_t i = 1; i <= max_clients; ++i) {
        if (i == local_idx) {
            continue;
        }
        const sdk::PlayerEntity ent(eng.get_client_entity(i));
        if (!ent.valid() || ent.dormant() || ent.health(netvars) > 0) {
            continue;
        }
        if (ent.observer_mode(netvars) <= 0) {
            continue;
        }
        void* tgt = eng.get_client_entity_from_handle(ent.observer_target_handle(netvars));
        if (tgt != observed_raw) {
            continue;
        }
        engine::PlayerInfo info{};
        if (eng.get_player_info(i, info) && !info.is_hltv && info.name[0] != '\0') {
            specs.emplace_back(info.name);
        }
    }
    ui::set_spectators(std::move(specs));
}

void update_client_impacts(sdk::PlayerEntity local) noexcept {
    if (!local.valid() || local.dormant()) {
        g_last_client_impact_count = 0;
        g_last_client_impact_player = nullptr;
        return;
    }
    const auto* base_ptr = reinterpret_cast<const std::uint8_t*>(local.raw());
    // C_CSPlayer::m_vecBulletVerifyListClient (client.dll 1.38.8.1: 0x11C50, stride 0x14, size +0x0C).
    const auto* elem_base = *reinterpret_cast<const std::uint8_t* const*>(base_ptr + 0x11C50);
    const auto count = *reinterpret_cast<const std::int32_t*>(base_ptr + 0x11C5C);
    if (!elem_base || count < 0 || count > 4096) {
        g_last_client_impact_count = 0;
        g_last_client_impact_player = local.raw();
        return;
    }
    if (local.raw() != g_last_client_impact_player || count < g_last_client_impact_count) {
        g_last_client_impact_count = 0;
        g_last_client_impact_player = local.raw();
    }
    if (ui::cfg_bool("k465") && count > g_last_client_impact_count) {
        const render::Color4u8 client_col = ui::cfg_color("k466");
        const double t = now_sec();
        for (std::int32_t i = g_last_client_impact_count; i < count; ++i) {
            const core::Vec3 pos =
                *reinterpret_cast<const core::Vec3*>(elem_base + static_cast<std::size_t>(i) * 20);
            if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) {
                continue;
            }
            if (g_debug_overlay) {
                add_box_overlay(pos, 2.0f, client_col, 4.0f);
            } else {
                std::scoped_lock lock(g_events_mtx);
                g_impacts.push_back({pos, client_col, t});
            }
        }
    }
    g_last_client_impact_count = count;
    g_last_client_impact_player = local.raw();
}

void apply_frame_stage(int stage) noexcept {
    if (stage != kFrameRenderStart) {
        return;
    }
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game()) {
        return;
    }

    sync_thirdperson_cinput(eng, netvars);

    const std::int32_t local_idx = eng.get_local_player();
    const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
    if (local.valid()) {
        if (local.health(netvars) > 0 && ui::cfg_key_active("k423")) {
            core::Vec3 tp_ang{};
            if (anti_aim::get_thirdperson_angles(tp_ang)) {
                local.set_local_view_angles(tp_ang);
            }
        }
        update_client_impacts(local);
        // Flash Removal (k445)
        static bool s_flash_touched = false;
        const float flash_pct = std::clamp(ui::cfg_float("k445", 0.0f), 0.0f, 100.0f);
        if (flash_pct > 0.01f || s_flash_touched) {
            local.set_flash_max_alpha(netvars, 255.0f * (1.0f - flash_pct / 100.0f));
            s_flash_touched = (flash_pct > 0.01f);
        }

        // Visual Recoil Removal (k443)
        if (ui::cfg_bool("k443") && local.health(netvars) > 0) {
            g_saved_aim_punch = local.aim_punch(netvars);
            g_saved_view_punch = local.view_punch(netvars);
            local.set_aim_punch(netvars, {});
            local.set_view_punch(netvars, {});
            g_recoil_suppressed = true;
        }

        // Radar (k331)
        if (ui::cfg_bool("k331")) {
            const std::int32_t local_team = local.team(netvars);
            const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);
            for (std::int32_t i = 1; i <= max_clients; ++i) {
                if (i == local_idx) {
                    continue;
                }
                const sdk::PlayerEntity ent(eng.get_client_entity(i));
                if (!ent.valid() || ent.dormant() || ent.health(netvars) <= 0) {
                    continue;
                }
                if (ent.team(netvars) != local_team) {
                    ent.set_spotted(netvars, true);
                }
            }
        }
    }

    // Switch knife side (k421) & Force Viewmodel In Scope (k417)
    if (local.valid()) {
        static bool s_knife_flipped = false;
        if (ui::cfg_bool("k421")) {
            const sdk::WeaponEntity aw(
                eng.get_client_entity_from_handle(local.active_weapon_handle(netvars)));
            const std::int16_t wid = aw.valid() ? aw.item_definition_index(netvars) : 0;
            const bool is_knife = (wid == 42 || wid == 59 || wid >= 500);
            if (is_knife != s_knife_flipped) {
                cvar_set_int("cl_righthand", is_knife ? 0 : 1);
                s_knife_flipped = is_knife;
            }
        } else if (s_knife_flipped) {
            cvar_set_int("cl_righthand", 1);
            s_knife_flipped = false;
        }

        if (ui::cfg_bool("k417") && local.is_scoped(netvars)) {
            cvar_set_int("r_drawviewmodel", 1);
        }
    }

    apply_smoke_materials(ui::cfg_index("k441", 0));
    apply_scope_materials(should_remove_scope());
    apply_world_modulation();
    apply_world_cvars();
    update_weather_entity();
}

void apply_frame_stage_post(int stage) noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (stage == kFrameNetUpdateEnd) {
        std::scoped_lock lock(g_lag_mtx);
        if (!eng.is_in_game()) {
            g_player_lag.fill(PlayerLagTracker{});
            return;
        }
        const auto* globals = engine::get_prediction().globals();
        const float cur_time = globals ? globals->cur_time : 0.0f;
        const std::int32_t local_idx = eng.get_local_player();
        const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);
        for (std::int32_t i = 1; i <= max_clients; ++i) {
            auto& slot = g_player_lag[static_cast<std::size_t>(i)];
            if (i == local_idx) {
                slot = PlayerLagTracker{};
                continue;
            }
            const sdk::PlayerEntity ent(eng.get_client_entity(i));
            if (!ent.valid() || ent.dormant() || ent.health(netvars) <= 0) {
                slot = PlayerLagTracker{};
                continue;
            }
            const float sim_time = ent.simulation_time(netvars);
            const core::Vec3 org = ent.origin(netvars);
            if (sim_time != slot.prev_sim_time) {
                if (slot.valid) {
                    if (sim_time < slot.max_sim_time) {
                        slot.shift_until = cur_time + 0.5f;
                    }
                    if (sim_time > slot.prev_sim_time) {
                        const float dx = org.x - slot.prev_origin.x;
                        const float dy = org.y - slot.prev_origin.y;
                        const float dz = org.z - slot.prev_origin.z;
                        slot.breaking_lc = (dx * dx + dy * dy + dz * dz) > 4096.0f;
                    } else {
                        slot.breaking_lc = false;
                    }
                }
                if (sim_time > slot.max_sim_time) {
                    slot.max_sim_time = sim_time;
                }
                slot.prev_sim_time = sim_time;
                slot.prev_origin = org;
                slot.valid = true;
            }
            slot.is_shifting = (cur_time <= slot.shift_until);
        }
        return;
    }

    if (stage != kFrameRenderStart) {
        return;
    }
    if (g_recoil_suppressed) {
        g_recoil_suppressed = false;
        const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
        if (local.valid()) {
            local.set_aim_punch(netvars, g_saved_aim_punch);
            local.set_view_punch(netvars, g_saved_view_punch);
        }
    }
    sync_thirdperson_cinput(eng, netvars);
    apply_tonemap_from_config();
}

// Must run BEFORE original ClientModeCSNormal::OverrideView (0x276D70),
// which reads CInput::CAM_IsThirdPerson (+0xA9) and CAM_GetCameraOffset (+0xAC).
void on_override_view_pre() noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    sync_thirdperson_cinput(eng, netvars);
}

void on_override_view(void* view_setup_ptr) noexcept {
    if (!view_setup_ptr) {
        return;
    }
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game()) {
        return;
    }

    auto* setup = static_cast<ViewSetup*>(view_setup_ptr);
    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    if (!local.valid()) {
        return;
    }

    const bool alive = local.health(netvars) > 0;
    const bool scoped = alive && local.is_scoped(netvars);
    const bool tp = alive && ui::cfg_key_active("k423");

    // Fallback if g_orig_override_view cleared CInput::m_fCameraInThirdPerson (e.g., sv_cheats 0):
    if (g_cinput) {
        auto* raw_in = reinterpret_cast<std::uint8_t*>(g_cinput);
        if (tp) {
            if (!*reinterpret_cast<bool*>(raw_in + 0xA9)) {
                core::Vec3 ang{};
                eng.get_view_angles(ang);
                const float dist = compute_thirdperson_distance(local, ang, setup->origin);
                const core::Vec3 fwd = angle_to_forward(ang);
                *reinterpret_cast<bool*>(raw_in + 0xA9) = true;
                *reinterpret_cast<core::Vec3*>(raw_in + 0xAC) = {ang.x, ang.y, dist};
                call_thirdperson_switch(local, true);
                setup->origin.x -= fwd.x * dist;
                setup->origin.y -= fwd.y * dist;
                setup->origin.z -= fwd.z * dist;
            }
        } else if (*reinterpret_cast<bool*>(raw_in + 0xA9)) {
            *reinterpret_cast<bool*>(raw_in + 0xA9) = false;
            *reinterpret_cast<core::Vec3*>(raw_in + 0xAC) = {};
            call_thirdperson_switch(local, false);
        }
    }

    // Lock local eye-Z to standing height (abs_origin.z + 64) during Fakeduck (0x401D1870).
    if (alive && engine::exploits::is_fakeducking()) {
        const core::Vec3 abs_org = local.abs_origin();
        if (tp) {
            core::Vec3 ang{};
            eng.get_view_angles(ang);
            const core::Vec3 locked_eye{abs_org.x, abs_org.y, abs_org.z + 64.0f};
            const float dist = compute_thirdperson_distance(local, ang, locked_eye);
            const core::Vec3 fwd = angle_to_forward(ang);
            setup->origin = {
                locked_eye.x - fwd.x * dist,
                locked_eye.y - fwd.y * dist,
                locked_eye.z - fwd.z * dist,
            };
        } else {
            setup->origin.z = abs_org.z + 64.0f;
        }
    }

    // Render FOV Add (k411), Zoom FOV (k420), Shift Zoom Level (k419), Zoom Animation (k446), Roll Add (k416)
    float target_fov = setup->fov;
    if (!scoped) {
        const float fov_add = ui::cfg_float("k411", 0.0f);
        if (std::fabs(fov_add) > 0.01f) {
            target_fov = std::clamp(setup->fov + fov_add, 40.0f, 140.0f);
        }
    } else {
        const float zoom_add = ui::cfg_float("k420", 0.0f);
        const float shift_add = ui::cfg_bool("k419") ? 15.0f : 0.0f;
        if (std::fabs(zoom_add + shift_add) > 0.01f) {
            target_fov = std::clamp(setup->fov + zoom_add + shift_add, 10.0f, 120.0f);
        }
    }
    static float s_anim_fov = 90.0f;
    if (ui::cfg_bool("k446")) {
        s_anim_fov += (target_fov - s_anim_fov) * 0.25f;
        setup->fov = s_anim_fov;
    } else {
        s_anim_fov = target_fov;
        setup->fov = target_fov;
    }
    const float roll_add = ui::cfg_float("k416", 0.0f);
    if (std::fabs(roll_add) > 0.01f) {
        setup->angles.z += roll_add;
    }
    if (tp) {
        // Clamp near clip plane in thirdperson to match ultrawide GetZNear (1.0f) so
        // forward-leaning/desync helmets never get sliced open near walls or low distance.
        setup->z_near = std::clamp(setup->z_near, 0.5f, 1.0f);
    }
}

float on_get_viewmodel_fov(float base_fov) noexcept {
    const float add = ui::cfg_float("k412", 0.0f);
    if (std::fabs(add) <= 0.01f) {
        return base_fov;
    }
    return std::clamp(base_fov + add, 30.0f, 130.0f);
}

namespace {
void update_post_screen_glow(const engine::NetvarManager& netvars,
                             void* local_raw) noexcept {
    if (!local_raw || !g_glow_manager || !g_glow_manager->defs || g_glow_manager->size <= 0) {
        return;
    }
    const sdk::PlayerEntity local(local_raw);
    const std::int32_t local_team = local.team(netvars);

    const ui::ModelGlowProfile glow_local = ui::get_model_glow_profile(0);
    const ui::ModelGlowProfile glow_enemy = ui::get_model_glow_profile(1);
    const ui::ModelGlowProfile glow_friendly = ui::get_model_glow_profile(2);
    if ((!glow_local.enabled || glow_local.style == 0) &&
        (!glow_enemy.enabled || glow_enemy.style == 0) &&
        (!glow_friendly.enabled || glow_friendly.style == 0)) {
        return;
    }

    const std::int32_t count = std::min<std::int32_t>(g_glow_manager->size, 2048);
    for (std::int32_t i = 0; i < count; ++i) {
        GlowObjectDefinition& def = g_glow_manager->defs[i];
        if (!def.entity || def.next_free_slot != -2) {
            continue;
        }
        const sdk::PlayerEntity ent(def.entity);
        const engine::ClientClass* cc = ent.client_class();
        if (!cc || !cc->network_name || std::strcmp(cc->network_name, "CCSPlayer") != 0) {
            continue;
        }
        if (ent.dormant() || ent.health(netvars) <= 0) {
            continue;
        }

        std::size_t team_idx = 1;
        if (def.entity == local_raw) {
            team_idx = 0;
        } else if (ent.team(netvars) == local_team) {
            team_idx = 2;
        }

        const ui::ModelGlowProfile& prof =
            (team_idx == 0) ? glow_local : ((team_idx == 1) ? glow_enemy : glow_friendly);
        if (!prof.enabled || prof.style == 0 || prof.color.a == 0) {
            continue;
        }
        if (team_idx == 0 && local.is_scoped(netvars) && ui::cfg_float("k425", 50.0f) >= 99.9f) {
            continue;
        }

        def.r = static_cast<float>(prof.color.r) / 255.0f;
        def.g = static_cast<float>(prof.color.g) / 255.0f;
        def.b = static_cast<float>(prof.color.b) / 255.0f;
        def.a = static_cast<float>(prof.color.a) / 255.0f;
        def.render_when_occluded = true;
        def.render_when_unoccluded = false;
        def.full_bloom_render = false;
        def.glow_style = static_cast<std::int32_t>(prof.style - 1);
    }
}
} // namespace

// Reconstructed from primordial.bin sub_401FA7E0 (DoPostScreenSpaceEffects Glow pass).
bool on_do_post_screen_space_effects() noexcept {
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game() || !eng.is_connected()) {
        clear_runtime_caches();
        return false;
    }
    g_in_post_screen_effects.store(true, std::memory_order_release);

    // Snapshot the main 3D camera WorldToScreenMatrix and rendered player geometry together
    // on the game thread so EndScene ESP never desyncs against async NetUpdate/SetupBones.
    const std::int32_t local_idx = eng.get_local_player();
    void* local_raw = eng.get_client_entity(local_idx);
    const sdk::PlayerEntity local(local_raw);

    g_esp_build_snap.valid = false;
    for (auto& p : g_esp_build_snap.players) {
        p.valid = false;
    }
    if (local.valid()) {
        g_esp_build_snap.valid = true;
        g_esp_build_snap.local_origin = local.abs_origin();
        eng.get_view_angles(g_esp_build_snap.view_angles);
        const bool need_skel = ui::cfg_bool("k355");
        const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);
        for (std::int32_t i = 1; i <= max_clients; ++i) {
            if (i == local_idx) {
                continue;
            }
            const sdk::PlayerEntity ent(eng.get_client_entity(i));
            if (!ent.valid() || ent.dormant() || ent.health(netvars) <= 0 ||
                ent.life_state(netvars) != 0) {
                continue;
            }
            auto& p = g_esp_build_snap.players[static_cast<std::size_t>(i)];
            p.valid = true;
            p.has_skeleton = false;
            p.origin = ent.abs_origin();
            p.mins = ent.mins(netvars);
            p.maxs = ent.maxs(netvars);
            p.view_offset = ent.view_offset(netvars);
            p.eye_angles = ent.eye_angles(netvars);
            if (need_skel) {
                p.has_skeleton = extract_skeleton_chains(ent, p.origin, p);
            }
        }
    }

    if (const float* live_w2s = eng.world_to_screen_matrix()) {
        std::scoped_lock lock(g_w2s_mtx);
        std::memcpy(g_cached_w2s.data(), live_w2s, sizeof(g_cached_w2s));
        g_has_cached_w2s = true;
        g_esp_snapshot = g_esp_build_snap;
    }

    // Run EngineTrace grenade trajectory, warnings, and crosshair traces safely on the game thread.
    update_grenade_prediction_game_thread();
    update_crosshair_and_warnings_game_thread();

    update_post_screen_glow(netvars, local_raw);

    // Suppress client.dll DoPostScreenSpaceEffects -> sub_103FAEA0 (zoomed_sniper / zoomed_rifle)
    // from enabling EnginePost blurred/dark vignette while scope removal is active.
    if (should_remove_scope() && local.valid() && local.is_scoped(netvars)) {
        local.set_scoped(netvars, false);
        return true;
    }
    return false;
}

void on_do_post_screen_space_effects_post(bool restore_scoped) noexcept {
    g_in_post_screen_effects.store(false, std::memory_order_release);
    if (!restore_scoped) {
        return;
    }
    const auto& eng = engine::get_engine();
    if (!eng.is_in_game() || !eng.is_connected()) {
        return;
    }
    const sdk::PlayerEntity local(eng.get_client_entity(eng.get_local_player()));
    if (local.valid()) {
        local.set_scoped(engine::get_netvars(), true);
    }
}

void on_fire_event_client_side(void* /*game_event*/) noexcept {
    // Handled via registered IGameEventListener2 (VisualsEventListener) for server-sent events.
}

namespace {

[[nodiscard]] std::string format_log_player_name(const engine::EngineClient& eng,
                                                 std::int32_t ent_idx) noexcept {
    if (ent_idx == 0) {
        return "world";
    }
    if (ent_idx < 0 || ent_idx > 64) {
        return "player";
    }
    engine::PlayerInfo pinfo{};
    if (!eng.get_player_info(ent_idx, pinfo)) {
        return "";
    }
    const std::size_t raw_len = strnlen(pinfo.name, sizeof(pinfo.name));
    if (raw_len == 0) {
        return "<blank>";
    }
    std::string name(pinfo.name, raw_len);
    if (name.size() > 12) {
        name.resize(12);
        name += "...";
    }
    return name;
}

[[nodiscard]] std::string hitgroup_log_name(std::int32_t hitgroup) noexcept {
    switch (hitgroup) {
    case 0: return "generic";
    case 1: return "head";
    case 2: return "chest";
    case 3: return "stomach";
    case 4:
    case 5: return "arm";
    case 6:
    case 7: return "leg";
    case 8: return "neck";
    case 10: return "gear";
    default: return std::to_string(hitgroup);
    }
}

[[nodiscard]] bool is_log_enemy(const engine::NetvarManager& netvars,
                                const sdk::PlayerEntity& local, std::int32_t local_idx,
                                const sdk::PlayerEntity& other, std::int32_t other_idx) noexcept {
    if (!local.valid() || !other.valid() || other_idx == local_idx || other_idx <= 0 ||
        other_idx > 64) {
        return false;
    }
    const std::int32_t l_team = local.team(netvars);
    const std::int32_t o_team = other.team(netvars);
    if ((l_team != 2 && l_team != 3) || (o_team != 2 && o_team != 3)) {
        return false;
    }
    if (o_team != l_team) {
        return true;
    }
    return engine::get_cvars().get_int("mp_teammates_are_enemies", 0) != 0;
}

[[nodiscard]] std::string_view format_purchase_item(const char* wpn) noexcept {
    if (!wpn || !*wpn) {
        return "";
    }
    std::string_view sv(wpn);
    if (sv.front() == 'i' && sv.size() > 5) {
        sv.remove_prefix(5); // strip "item_"
        if (!sv.empty() && sv.front() == 'a') {
            return "kevlar + helmet";
        }
        return sv;
    }
    if (sv.front() == 'w' && sv.size() > 7) {
        sv.remove_prefix(7); // strip "weapon_"
    }
    return sv;
}

[[nodiscard]] bool is_knife_event_weapon(std::string_view wpn) noexcept {
    return wpn == "bayonet" || (wpn.size() >= 5 && wpn.compare(0, 5, "knife") == 0);
}

[[nodiscard]] bool is_planted_c4_explosion_window(
    const engine::EngineClient& eng, const engine::NetvarManager& netvars) noexcept {
    const auto* globals = engine::get_prediction().globals();
    const float cur_time = globals ? globals->cur_time : 0.0f;
    const std::int32_t highest = eng.get_highest_entity_index();
    for (std::int32_t i = 65; i <= highest; ++i) {
        const sdk::PlayerEntity ent(eng.get_client_entity(i));
        if (!ent.valid()) {
            continue;
        }
        const engine::ClientClass* cc = ent.client_class();
        if (!cc || !cc->network_name || std::strcmp(cc->network_name, "CPlantedC4") != 0) {
            continue;
        }
        const float delta = ent.c4_blow_time(netvars) - cur_time;
        if (delta <= 0.0f && delta > -2.5f) {
            return true;
        }
    }
    return false;
}

void handle_game_event(void* game_event) noexcept {
    if (!game_event) {
        return;
    }
    using GetNameFn = const char*(__thiscall*)(void*);
    using GetIntFn = std::int32_t(__thiscall*)(void*, const char*, std::int32_t);
    using GetFloatFn = float(__thiscall*)(void*, const char*, float);
    using GetStringFn = const char*(__thiscall*)(void*, const char*, const char*);

    const char* name = get_vfunc<GetNameFn>(game_event, 1)(game_event);
    if (!name) {
        return;
    }

    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    const std::int32_t local_idx = eng.get_local_player();
    const double t = now_sec();

    if (std::strcmp(name, "player_hurt") == 0) {
        const std::int32_t attacker_uid = get_vfunc<GetIntFn>(game_event, 6)(game_event, "attacker", 0);
        const std::int32_t victim_uid = get_vfunc<GetIntFn>(game_event, 6)(game_event, "userid", 0);
        const std::int32_t attacker_idx = eng.get_player_for_user_id(attacker_uid);
        const std::int32_t victim_idx = eng.get_player_for_user_id(victim_uid);
        const std::int32_t dmg = get_vfunc<GetIntFn>(game_event, 6)(game_event, "dmg_health", 0);
        const std::int32_t rem_hp = get_vfunc<GetIntFn>(game_event, 6)(game_event, "health", 0);
        const std::int32_t hitgroup = get_vfunc<GetIntFn>(game_event, 6)(game_event, "hitgroup", 0);
        const char* wpn_cstr = get_vfunc<GetStringFn>(game_event, 9)(game_event, "weapon", "");
        const std::string_view wpn = wpn_cstr ? std::string_view(wpn_cstr) : std::string_view{};

        resolver::on_player_hurt(victim_uid, attacker_uid, hitgroup, dmg);

        const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
        const sdk::PlayerEntity victim(eng.get_client_entity(victim_idx));

        // Hurt Info Log (victim == local && attacker != local) — primordial.bin sub_40195D60
        if (attacker_idx != local_idx && victim_idx == local_idx) {
            const bool to_screen =
                ui::info_log_enabled(ui::InfoLogChannel::screen, ui::InfoLogType::hurt);
            const bool to_console =
                ui::info_log_enabled(ui::InfoLogChannel::console, ui::InfoLogType::hurt);
            if (to_screen || to_console) {
                std::vector<ui::InfoLogSegment> segs;
                const sdk::PlayerEntity attacker(
                    (attacker_uid > 0 && attacker_idx >= 1 && attacker_idx <= 64)
                        ? eng.get_client_entity(attacker_idx)
                        : nullptr);
                if (attacker.valid()) {
                    segs.push_back({"hurt by ", false});
                    segs.push_back({format_log_player_name(eng, attacker_idx), true});
                    segs.push_back({" in ", false});
                    segs.push_back({hitgroup_log_name(hitgroup), true});
                    segs.push_back({" for ", false});
                    segs.push_back({std::to_string(dmg), true});
                    segs.push_back({" hp", false});
                } else {
                    const bool is_bomb = is_planted_c4_explosion_window(eng, netvars);
                    if (rem_hp <= 0) {
                        segs.push_back(
                            {is_bomb ? "died to bomb explosion" : "died to fall damage", false});
                    } else {
                        segs.push_back({"took ", false});
                        segs.push_back({std::to_string(dmg), true});
                        segs.push_back({is_bomb ? " dmg from bomb explosion"
                                                : " dmg from fall damage",
                                        false});
                    }
                }
                ui::push_info_log(std::move(segs), to_screen, to_console, false);
            }
            return;
        }

        if (attacker_idx != local_idx || victim_idx == local_idx) {
            return;
        }

        // Damage Info Log (attacker == local && is_enemy(victim)) — primordial.bin sub_40195D60
        if (is_log_enemy(netvars, local, local_idx, victim, victim_idx)) {
            const bool to_screen =
                ui::info_log_enabled(ui::InfoLogChannel::screen, ui::InfoLogType::damage);
            const bool to_console =
                ui::info_log_enabled(ui::InfoLogChannel::console, ui::InfoLogType::damage);
            if (to_screen || to_console) {
                std::vector<ui::InfoLogSegment> segs;
                const std::string vname = format_log_player_name(eng, victim_idx);
                if (wpn == "hegrenade") {
                    segs.push_back({"naded ", false});
                    segs.push_back({vname, true});
                } else if (wpn == "inferno") {
                    segs.push_back({"burned ", false});
                    segs.push_back({vname, true});
                } else if (wpn == "taser") {
                    segs.push_back({"tased ", false});
                    segs.push_back({vname, true});
                } else if (is_knife_event_weapon(wpn)) {
                    segs.push_back({"knifed ", false});
                    segs.push_back({vname, true});
                } else {
                    segs.push_back({"hit ", false});
                    segs.push_back({vname, true});
                    segs.push_back({" in ", false});
                    segs.push_back({hitgroup_log_name(hitgroup), true});
                }
                segs.push_back({" for ", false});
                segs.push_back({std::to_string(dmg), true});
                segs.push_back({" hp (", false});
                if (rem_hp > 0) {
                    segs.push_back({std::to_string(rem_hp), true});
                    segs.push_back({" hp remaining)", false});
                } else {
                    segs.push_back({"dead", true});
                    segs.push_back({")", false});
                }
                ui::push_info_log(std::move(segs), to_screen, to_console, false);
            }
        }

        const render::Color4u8 col =
            (rem_hp <= 0) ? ui::cfg_color("k476")
                          : ((hitgroup == 1) ? ui::cfg_color("k475") : ui::cfg_color("k474"));

        const core::Vec3 vpos = victim.valid() ? victim.abs_origin() : core::Vec3{};

        {
            std::scoped_lock lock(g_events_mtx);
            g_hitmarker.last_hit_sec = t;
            g_hitmarker.world_pos = {vpos.x, vpos.y, vpos.z + 48.0f};
            g_hitmarker.color = col;
            if (ui::cfg_bool("k477") && dmg > 0 && victim.valid()) {
                g_damages.push_back({vpos, dmg, col, t});
            }
            if (ui::cfg_bool("k478") && victim.valid()) {
                g_particle_bursts.push_back(
                    {{vpos.x, vpos.y, vpos.z + 44.0f}, ui::cfg_color("k479"), t});
            }
            const ui::ModelChamsProfile hit_prof = ui::get_model_chams_profile(1, 3);
            if (hit_prof.enabled && hit_prof.style != 0 && victim.valid() &&
                victim_idx >= 1 && victim_idx <= 64) {
                const core::Matrix3x4* vb = nullptr;
                std::int32_t vcnt = 0;
                if (victim.cached_bone_data(vb, vcnt) && vb && vcnt > 0) {
                    if (ui::cfg_bool("k375")) {
                        g_hit_models.erase(
                            std::remove_if(g_hit_models.begin(), g_hit_models.end(),
                                           [victim_idx](const HitModelRecord& r) {
                                               return r.entity_index == victim_idx;
                                           }),
                            g_hit_models.end());
                    }
                    HitModelRecord hrec{};
                    hrec.entity_index = victim_idx;
                    hrec.time_sec = t;
                    const std::int32_t cp =
                        std::min<std::int32_t>(vcnt, static_cast<std::int32_t>(animation::kMaxBones));
                    std::memcpy(hrec.bones.data(), vb,
                                static_cast<std::size_t>(cp) * sizeof(core::Matrix3x4));
                    g_hit_models.push_back(std::move(hrec));
                    while (g_hit_models.size() > 24) {
                        g_hit_models.pop_front();
                    }
                }
            }
        }

        // Hitsound / Killsound (k480 / k481) + Volume (k482) — primordial.bin sub_4020D0B0
        auto play_hit_index = [](std::size_t idx) noexcept {
            const float vol = std::clamp(ui::cfg_float("k482", 50.0f) / 100.0f, 0.0f, 1.0f);
            if (vol <= 0.01f) {
                return;
            }
            if (idx == 1) {
                surface_play_sound("buttons/arena_switch_press_02.wav");
            } else if (idx == 2) {
                if (!g_custom_hitsounds.empty()) {
                    std::ifstream f(g_custom_hitsounds.front(), std::ios::binary);
                    if (f) {
                        std::vector<std::uint8_t> buf((std::istreambuf_iterator<char>(f)),
                                                      std::istreambuf_iterator<char>());
                        // Parse RIFF chunks to find actual "data" chunk and scale 16-bit PCM safely
                        if (buf.size() > 44 && std::memcmp(buf.data(), "RIFF", 4) == 0 &&
                            std::memcmp(buf.data() + 8, "WAVE", 4) == 0) {
                            std::uint16_t bits_per_sample = 0;
                            std::size_t data_off = 0;
                            std::size_t data_sz = 0;
                            std::size_t pos = 12;
                            while (pos + 8 <= buf.size()) {
                                const std::uint32_t csz =
                                    *reinterpret_cast<const std::uint32_t*>(buf.data() + pos + 4);
                                if (std::memcmp(buf.data() + pos, "fmt ", 4) == 0 &&
                                    pos + 8 + 16 <= buf.size()) {
                                    bits_per_sample = *reinterpret_cast<const std::uint16_t*>(
                                        buf.data() + pos + 8 + 14);
                                } else if (std::memcmp(buf.data() + pos, "data", 4) == 0) {
                                    data_off = pos + 8;
                                    data_sz = std::min<std::size_t>(csz, buf.size() - data_off);
                                    break;
                                }
                                pos += 8 + csz + (csz & 1u);
                            }
                            if (bits_per_sample == 16 && data_off > 0 && data_sz >= 2) {
                                auto* samples =
                                    reinterpret_cast<std::int16_t*>(buf.data() + data_off);
                                const std::size_t n = data_sz / 2;
                                for (std::size_t s = 0; s < n; ++s) {
                                    samples[s] = static_cast<std::int16_t>(
                                        static_cast<float>(samples[s]) * vol);
                                }
                                std::scoped_lock wlock(g_wav_mtx);
                                PlaySoundA(nullptr, nullptr, 0); // stop prior async playback before freeing buffer
                                g_scaled_wav_buf = std::move(buf);
                                PlaySoundA(reinterpret_cast<const char*>(g_scaled_wav_buf.data()),
                                           nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
                                return;
                            }
                        }
                    }
                    PlaySoundA(g_custom_hitsounds.front().c_str(), nullptr,
                               SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
                } else {
                    surface_play_sound("buttons/blip1.wav");
                }
            }
        };
        if (rem_hp <= 0 && ui::cfg_index("k481", 0) != 0) {
            play_hit_index(ui::cfg_index("k481", 0));
        } else if (ui::cfg_index("k480", 0) != 0) {
            play_hit_index(ui::cfg_index("k480", 0));
        }
    } else if (std::strcmp(name, "bullet_impact") == 0) {
        const std::int32_t uid = get_vfunc<GetIntFn>(game_event, 6)(game_event, "userid", 0);
        const std::int32_t shooter_idx = eng.get_player_for_user_id(uid);
        const float ix = get_vfunc<GetFloatFn>(game_event, 8)(game_event, "x", 0.0f);
        const float iy = get_vfunc<GetFloatFn>(game_event, 8)(game_event, "y", 0.0f);
        const float iz = get_vfunc<GetFloatFn>(game_event, 8)(game_event, "z", 0.0f);
        const core::Vec3 impact_pos{ix, iy, iz};

        const sdk::PlayerEntity shooter(eng.get_client_entity(shooter_idx));
        const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
        if (!shooter.valid() || !local.valid()) {
            return;
        }

        const bool is_local = (shooter_idx == local_idx);
        const bool is_enemy = (!is_local && shooter.team(netvars) != local.team(netvars));

        if (is_local) {
            resolver::on_bullet_impact(uid, impact_pos);
        } else if (is_enemy) {
            anti_aim::notify_enemy_shot(shooter_idx);
        }

        if (is_local && ui::cfg_bool("k465") && g_debug_overlay) {
            add_box_overlay(impact_pos, 2.0f, ui::cfg_color("k467"), 4.0f);
        }

        std::scoped_lock lock(g_events_mtx);
        if (is_local && ui::cfg_bool("k465") && !g_debug_overlay) {
            g_impacts.push_back({impact_pos, ui::cfg_color("k467"), t});
        }

        bool draw_tracer = false;
        render::Color4u8 tcol{255, 255, 255, 255};
        if (is_local && (ui::cfg_bool("k516") || ui::cfg_bool("k518"))) {
            draw_tracer = true;
            tcol = ui::cfg_bool("k516") ? ui::cfg_color("k517") : ui::cfg_color("k519");
        } else if (is_enemy && ui::cfg_bool("k514")) {
            draw_tracer = true;
            tcol = ui::cfg_color("k515");
        } else if (!is_local && !is_enemy && ui::cfg_bool("k520")) {
            draw_tracer = true;
            tcol = ui::cfg_color("k521");
        }

        if (draw_tracer) {
            const core::Vec3 so = shooter.abs_origin();
            const core::Vec3 vo = shooter.view_offset(netvars);
            const core::Vec3 start{so.x + vo.x, so.y + vo.y, so.z + vo.z - 2.0f};
            const float width = std::clamp(ui::cfg_float("k522", 2.0f), 0.1f, 5.0f);
            const float dur_f = std::clamp(ui::cfg_float("k523", 2.0f), 0.1f, 10.0f);
            const std::size_t tracer_type = ui::cfg_index("k524", 0); // 0 = Beam, 1 = Line
            if (tracer_type == 1) {
                g_tracers.push_back({start, impact_pos, tcol, width, t, static_cast<double>(dur_f)});
            } else {
                // 1:1 primordial.bin sub_40202240 3D beam via IViewRenderBeams (sprites/laserbeam.vmt);
                // fall back to 2D overlay line only if beam interface is unavailable.
                if (!spawn_primordial_beam(start, impact_pos, tcol, width, dur_f)) {
                    g_tracers.push_back(
                        {start, impact_pos, tcol, width, t, static_cast<double>(dur_f)});
                }
            }
        }
    } else if (std::strcmp(name, "item_purchase") == 0) {
        const bool to_screen =
            ui::info_log_enabled(ui::InfoLogChannel::screen, ui::InfoLogType::purchase);
        const bool to_console =
            ui::info_log_enabled(ui::InfoLogChannel::console, ui::InfoLogType::purchase);
        if (!to_screen && !to_console) {
            return;
        }
        const std::int32_t uid = get_vfunc<GetIntFn>(game_event, 6)(game_event, "userid", 0);
        const std::int32_t buyer_idx = eng.get_player_for_user_id(uid);
        const sdk::PlayerEntity buyer(eng.get_client_entity(buyer_idx));
        const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
        if (!is_log_enemy(netvars, local, local_idx, buyer, buyer_idx)) {
            return;
        }
        const char* wpn = get_vfunc<GetStringFn>(game_event, 9)(game_event, "weapon", "");
        if (!wpn || !*wpn || std::strstr(wpn, "unknown") != nullptr) {
            return;
        }
        const std::string_view item = format_purchase_item(wpn);
        if (item.empty()) {
            return;
        }
        ui::push_info_log(
            {{format_log_player_name(eng, buyer_idx), true},
             {" bought ", false},
             {std::string(item), true}},
            to_screen, to_console, false);
    }
}
} // namespace

void render_esp(render::DrawListWrapper& dl, std::int32_t screen_w, std::int32_t screen_h) noexcept {
    if (screen_w <= 0 || screen_h <= 0) {
        return;
    }
    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();
    if (!eng.is_in_game() || !eng.is_connected()) {
        clear_runtime_caches();
        return;
    }

    const std::int32_t local_idx = eng.get_local_player();
    const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
    if (!local.valid()) {
        return;
    }

    // Color Correction full-screen tint (k452..k459)
    if (ui::cfg_bool("k452")) {
        const float r_add = ui::cfg_float("k453", 0.0f);
        const float g_add = ui::cfg_float("k454", 0.0f);
        const float b_add = ui::cfg_float("k455", 0.0f);
        const float y_add = ui::cfg_float("k456", 0.0f);
        const float mono = ui::cfg_float("k457", 0.0f);
        const float sat = ui::cfg_float("k458", 0.0f);
        const float ghost = ui::cfg_float("k459", 0.0f);
        const float rr = std::clamp(r_add + y_add * 0.8f + mono * 0.5f, 0.0f, 100.0f);
        const float gg = std::clamp(g_add + y_add * 0.8f + mono * 0.5f, 0.0f, 100.0f);
        const float bb = std::clamp(b_add + mono * 0.5f, 0.0f, 100.0f);
        const float strength =
            std::clamp((std::max({rr, gg, bb, sat, ghost}) / 100.0f) * 90.0f, 0.0f, 110.0f);
        if (strength > 1.0f) {
            dl.add_filled_rect(
                {0, 0}, {screen_w, screen_h},
                {static_cast<std::uint8_t>(std::clamp(rr * 2.55f, 0.0f, 255.0f)),
                 static_cast<std::uint8_t>(std::clamp(gg * 2.55f, 0.0f, 255.0f)),
                 static_cast<std::uint8_t>(std::clamp(bb * 2.55f, 0.0f, 255.0f)),
                 static_cast<std::uint8_t>(strength)});
        }
    }

    std::array<float, 16> w2s_copy{};
    auto& scene_snap = g_esp_render_snap;
    scene_snap.valid = false;
    bool has_w2s = false;
    {
        std::scoped_lock lock(g_w2s_mtx);
        if (g_has_cached_w2s) {
            w2s_copy = g_cached_w2s;
            scene_snap = g_esp_snapshot;
            has_w2s = true;
        }
    }
    const float* w2s = has_w2s ? w2s_copy.data() : eng.world_to_screen_matrix();
    const float fw = static_cast<float>(screen_w);
    const float fh = static_cast<float>(screen_h);

    std::array<PlayerLagTracker, 65> lag_copy{};
    {
        std::scoped_lock lock(g_lag_mtx);
        lag_copy = g_player_lag;
    }

    // Custom Scope / Scope Arc Removal (k440, k469..k472)
    if (local.health(netvars) > 0 && local.is_scoped(netvars)) {
        render_custom_scope(dl, screen_w, screen_h);
    }

    // Crosshair extras & Grenade Prediction
    if (local.health(netvars) > 0) {
        render_crosshair_extras(dl, local, screen_w, screen_h);
        if (w2s) {
            render_grenade_prediction(dl, local, w2s, fw, fh);
        }
    }

    // World Items ESP (Dropped Weapons, Bomb, Defuser, Projectiles, Fire)
    if (w2s) {
        render_world_items_esp(dl, w2s, fw, fh);
    }

    // Hitmarker, Damage Indicators, Bullet Tracers, Impacts
    render_events_overlay(dl, w2s, screen_w, screen_h);

    if (!w2s || !ui::cfg_key_active("k329")) {
        return;
    }

    const std::int32_t local_team = local.team(netvars);
    const core::Vec3 local_origin = scene_snap.valid ? scene_snap.local_origin : local.abs_origin();
    core::Vec3 view_angles{};
    if (scene_snap.valid) {
        view_angles = scene_snap.view_angles;
    } else {
        eng.get_view_angles(view_angles);
    }

    const bool show_friendly = (ui::cfg_index("k327", 0) == 1);
    const bool visible_only = ui::cfg_bool("k330");
    const std::size_t tracer_mode = ui::cfg_index("k332", 0);
    const render::Color4u8 tracer_col = ui::cfg_color("k333");
    const render::Color4u8 frame_col = ui::cfg_color("k335");
    const bool show_name = ui::cfg_bool("k336");
    const render::Color4u8 name_col = ui::cfg_color("k337");
    const bool hp_bar = ui::cfg_multi("k338", 0);
    const bool hp_text = ui::cfg_multi("k338", 1);
    const bool hp_hide_full = ui::cfg_multi("k338", 2);
    const render::Color4u8 hp_empty = ui::cfg_color("k339");
    const render::Color4u8 hp_full = ui::cfg_color("k340");
    const std::size_t wpn_mode = ui::cfg_index("k341", 0);
    const render::Color4u8 wpn_col = ui::cfg_color("k342");
    const bool ammo_bar = ui::cfg_multi("k345", 0);
    const bool ammo_text = ui::cfg_multi("k345", 1);
    const render::Color4u8 ammo_col = ui::cfg_color("k346");
    const bool aim_lines = ui::cfg_bool("k350");
    const render::Color4u8 aim_col = ui::cfg_color("k351");
    const render::Color4u8 flag_col = ui::cfg_color("k353");
    const render::Color4u8 flag_hl = ui::cfg_color("k354");
    const bool skeleton = ui::cfg_bool("k355");
    const render::Color4u8 skel_col = ui::cfg_color("k356");
    const bool dir_arrows = ui::cfg_bool("k359");
    const render::Color4u8 dir_col = ui::cfg_color("k360");
    const bool dir_offscreen = ui::cfg_bool("k362");
    const bool dir_draw_esp = ui::cfg_bool("k363");
    const float dir_dist = ui::cfg_float("k365", 50.0f);
    const float dir_size = ui::cfg_float("k366", 10.0f);
    const double cur_time = now_sec();

    if (g_esp_anim_dirty.exchange(false, std::memory_order_relaxed)) {
        g_esp_anim.fill({});
    }

    const std::int32_t max_clients = std::clamp(eng.get_max_clients(), 1, 64);
    for (std::int32_t i = 1; i <= max_clients; ++i) {
        if (i == local_idx) {
            continue;
        }
        const sdk::PlayerEntity ent(eng.get_client_entity(i));
        if (!ent.valid() || ent.dormant()) {
            continue;
        }
        const std::int32_t hp = ent.health(netvars);
        if (hp <= 0 || ent.life_state(netvars) != 0) {
            continue;
        }
        const std::int32_t team = ent.team(netvars);
        if (!show_friendly && team == local_team) {
            continue;
        }
        if (visible_only &&
            !g_player_visible[static_cast<std::size_t>(i)].load(std::memory_order_relaxed)) {
            continue;
        }

        // Smooth animated HP bar tracking (primordial.bin sub_401FF4E0)
        auto& anim = g_esp_anim[static_cast<std::size_t>(i)];
        const float dt_anim =
            (anim.last_update_sec > 0.0)
                ? std::clamp(static_cast<float>(cur_time - anim.last_update_sec), 0.0f, 0.1f)
                : 0.016f;
        anim.last_update_sec = cur_time;
        const float target_hp = static_cast<float>(std::clamp(hp, 0, 100));
        if (anim.display_hp < target_hp || std::fabs(anim.display_hp - target_hp) > 100.0f) {
            anim.display_hp = target_hp;
        } else {
            anim.display_hp = std::max(target_hp, anim.display_hp - dt_anim * 180.0f);
        }

        const auto& psnap = scene_snap.players[static_cast<std::size_t>(i)];
        const bool use_snap = scene_snap.valid && psnap.valid;
        const core::Vec3 origin = use_snap ? psnap.origin : ent.abs_origin();
        const core::Vec3 pmins = use_snap ? psnap.mins : ent.mins(netvars);
        const core::Vec3 pmaxs = use_snap ? psnap.maxs : ent.maxs(netvars);
        ScreenBox box{};
        const bool on_screen = compute_player_bbox(w2s, origin, pmins, pmaxs, fw, fh, box);

        ScreenBox arrow_box{};
        bool drew_arrow = false;
        if (dir_arrows && (!dir_offscreen || !on_screen)) {
            const render::Color4u8 acol =
                (ui::cfg_color("k364").a > 0 && !on_screen) ? ui::cfg_color("k364") : dir_col;
            arrow_box = draw_direction_arrow(dl, local_origin, origin, view_angles.y, screen_w,
                                             screen_h, dir_dist, dir_size, acol);
            drew_arrow = true;
        }

        const bool draw_on_arrow = (!on_screen && drew_arrow && (dir_draw_esp || ui::cfg_bool("k361")));
        if (!on_screen && !draw_on_arrow) {
            continue;
        }
        const ScreenBox active_box = on_screen ? box : arrow_box;

        if (on_screen) {
            // History Skeleton (k357 / k358) — bound strictly to real Backtrack records
            if (ui::cfg_bool("k357")) {
                if (const auto query = g_backtrack_query.load(std::memory_order_acquire)) {
                    BacktrackBoneRecord bt{};
                    if (query(i, bt) && bt.bones && bt.count > 0) {
                        const StudioHdr* hdr = get_studio_model(ent.get_model());
                        const StudioHitboxSet* set = hdr ? hdr->hitbox_set(0) : nullptr;
                        if (set && set->num_hitboxes > 0) {
                            const render::Color4u8 hcol = ui::cfg_color("k358");
                            auto draw_hchain = [&](const std::int32_t* chain, std::size_t count) {
                                ui::Point2i pts[8]{};
                                for (std::size_t k = 0; k < count; ++k) {
                                    const StudioBbox* hb = set->hitbox(chain[k]);
                                    if (!hb || hb->bone < 0 || hb->bone >= bt.count) return;
                                    const auto& m = bt.bones[hb->bone].m;
                                    float sx = 0.0f, sy = 0.0f;
                                    if (!world_to_screen(w2s, {m[0][3], m[1][3], m[2][3]}, fw, fh,
                                                         sx, sy))
                                        return;
                                    pts[k] = {static_cast<std::int32_t>(sx),
                                              static_cast<std::int32_t>(sy)};
                                }
                                for (std::size_t k = 0; k + 1 < count; ++k) {
                                    dl.add_line(pts[k], pts[k + 1], hcol, 1.0f);
                                }
                            };
                            static constexpr std::int32_t kSpine[5] = {0, 1, 6, 5, 3};
                            static constexpr std::int32_t kArms[7] = {14, 18, 17, 1, 15, 16, 13};
                            static constexpr std::int32_t kLegs[7] = {12, 10, 8, 3, 7, 9, 11};
                            draw_hchain(kSpine, 5);
                            draw_hchain(kArms, 7);
                            draw_hchain(kLegs, 7);
                        }
                    }
                }
            }

            // Skeleton (k355 / k356)
            if (skeleton) {
                if (use_snap && psnap.has_skeleton) {
                    draw_skeleton_chain_points(dl, psnap.spine.data(), psnap.spine.size(), w2s, fw,
                                               fh, skel_col);
                    draw_skeleton_chain_points(dl, psnap.arms.data(), psnap.arms.size(), w2s, fw,
                                               fh, skel_col);
                    draw_skeleton_chain_points(dl, psnap.legs.data(), psnap.legs.size(), w2s, fw,
                                               fh, skel_col);
                } else {
                    draw_player_skeleton(dl, ent, origin, w2s, fw, fh, skel_col);
                }
            }

            // Aim Lines (k350 / k351)
            if (aim_lines) {
                const core::Vec3 vo = use_snap ? psnap.view_offset : ent.view_offset(netvars);
                const core::Vec3 eye{origin.x + vo.x, origin.y + vo.y, origin.z + vo.z};
                const core::Vec3 eye_ang = use_snap ? psnap.eye_angles : ent.eye_angles(netvars);
                const core::Vec3 fwd = angle_to_forward(eye_ang);
                const core::Vec3 end{eye.x + fwd.x * 160.0f, eye.y + fwd.y * 160.0f,
                                     eye.z + fwd.z * 160.0f};
                float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
                if (world_to_screen(w2s, eye, fw, fh, x0, y0) &&
                    world_to_screen(w2s, end, fw, fh, x1, y1)) {
                    dl.add_line({static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0)},
                                {static_cast<std::int32_t>(x1), static_cast<std::int32_t>(y1)},
                                aim_col, 1.0f);
                }
            }

            // Tracers (k332: 1=Top, 2=Middle, 3=Bottom — sub_401FC6F0)
            if (tracer_mode != 0) {
                ui::Point2i start{screen_w / 2, screen_h};
                if (tracer_mode == 1) start.y = 0;
                else if (tracer_mode == 2) start.y = screen_h / 2;
                dl.add_line(start, {active_box.x + active_box.w / 2, active_box.y + active_box.h},
                            tracer_col, 1.0f);
            }
        }

        const render::Color4u8 bar_bg =
            (frame_col.a > 0) ? frame_col : render::Color4u8{45, 45, 45, 170};

        // Name (k336 — original Primordial: crisp regular font with 1px black outline, no gray box)
        engine::PlayerInfo pinfo{};
        const bool has_pinfo = eng.get_player_info(i, pinfo);
        if (show_name && has_pinfo && pinfo.name[0] != '\0') {
            const auto tsz = dl.calc_text_size(pinfo.name);
            const std::int32_t nx = active_box.x + (active_box.w - tsz.x) / 2;
            const std::int32_t ny = active_box.y - tsz.y - 2;
            dl.add_text({nx, ny}, name_col, pinfo.name, render::TextAlign::left,
                        render::text_outline);
        }

        // Health Bar & Text (k338 — exact geometry & 1px black outline matching original Primordial)
        if (hp_bar || hp_text) {
            const float hp_frac = std::clamp(anim.display_hp / 100.0f, 0.0f, 1.0f);
            const render::Color4u8 hp_col = render::color_lerp(hp_empty, hp_full, hp_frac);
            if (hp_bar && !(hp_hide_full && hp >= 100)) {
                const std::int32_t bar_x = active_box.x - 6;
                const std::int32_t inner_h = std::max<std::int32_t>(1, active_box.h - 2);
                const std::int32_t fill_h = std::clamp(
                    static_cast<std::int32_t>(std::round(static_cast<float>(inner_h) * hp_frac)), 1,
                    inner_h);
                dl.add_filled_rect({bar_x, active_box.y}, {4, active_box.h}, bar_bg);
                dl.add_filled_rect({bar_x + 1, active_box.y + (active_box.h - 1) - fill_h},
                                   {2, fill_h}, hp_col);
            }
            if (hp_text && !(hp_hide_full && hp >= 100)) {
                char hp_buf[16];
                std::snprintf(hp_buf, sizeof(hp_buf), "%d", hp);
                const std::int32_t tx = active_box.x + (hp_bar ? -8 : -2);
                dl.add_text_small({tx, active_box.y - 1}, {255, 255, 255, 255}, hp_buf,
                                  render::TextAlign::right, render::text_outline);
            }
        }

        // Bottom elements: Ammo bar + [Weapon Icon/Text] (ammo) on same line (exact original layout)
        std::int32_t bottom_y = active_box.y + active_box.h + 2;
        const sdk::WeaponEntity wpn(
            eng.get_client_entity_from_handle(ent.active_weapon_handle(netvars)));
        const std::int16_t def_idx = wpn.valid() ? wpn.item_definition_index(netvars) : 0;
        const std::int32_t clip = wpn.valid() ? wpn.clip1(netvars) : -1;

        if (ammo_bar && wpn.valid() && clip >= 0) {
            const std::int32_t max_clip = std::max(1, weapon_max_clip(def_idx));
            const float frac =
                std::clamp(static_cast<float>(clip) / static_cast<float>(max_clip), 0.0f, 1.0f);
            const std::int32_t inner_w = std::max<std::int32_t>(0, active_box.w - 2);
            const std::int32_t fill_w =
                static_cast<std::int32_t>(std::round(static_cast<float>(inner_w) * frac));
            dl.add_filled_rect({active_box.x, bottom_y}, {active_box.w, 4}, bar_bg);
            if (fill_w > 0) {
                dl.add_filled_rect({active_box.x + 1, bottom_y + 1}, {fill_w, 2}, ammo_col);
            }
            bottom_y += 6;
        }

        const bool has_ammo_txt = ammo_text && wpn.valid() && clip >= 0;
        char ammo_paren[20]{};
        if (has_ammo_txt) {
            std::snprintf(ammo_paren, sizeof(ammo_paren), "(%d)", clip);
        }

        if (wpn_mode != 0 && wpn.valid()) {
            const render::WeaponIconId icon =
                (wpn_mode == 2) ? weapon_icon_from_id(def_idx) : render::WeaponIconId::none;
            if (icon != render::WeaponIconId::none) {
                const float icon_pct = std::clamp(ui::cfg_float("k343", 45.0f), 10.0f, 100.0f);
                const float icon_h = 6.0f + (icon_pct / 100.0f) * 14.0f;
                const auto isz = dl.weapon_icon_size(icon, icon_h);
                if (has_ammo_txt) {
                    const auto asz = dl.calc_text_size_small(ammo_paren);
                    const std::int32_t total_w = isz.x + 3 + asz.x;
                    const std::int32_t start_x = active_box.x + (active_box.w - total_w) / 2;
                    dl.add_weapon_icon({start_x, bottom_y}, wpn_col, icon, icon_h);
                    dl.add_text_small({start_x + isz.x + 3, bottom_y + (isz.y - asz.y) / 2},
                                      ammo_col, ammo_paren, render::TextAlign::left,
                                      render::text_outline);
                } else {
                    dl.add_weapon_icon({active_box.x + (active_box.w - isz.x) / 2, bottom_y},
                                       wpn_col, icon, icon_h);
                }
                bottom_y += isz.y + 2;
            } else {
                std::string label = weapon_name_from_id(def_idx);
                if (has_ammo_txt) {
                    label += ' ';
                    label += ammo_paren;
                }
                dl.add_text_small({active_box.x + active_box.w / 2, bottom_y}, wpn_col,
                                  label.c_str(), render::TextAlign::center_x, render::text_outline);
                bottom_y += 10;
            }
        } else if (has_ammo_txt) {
            dl.add_text_small({active_box.x + active_box.w / 2, bottom_y}, ammo_col, ammo_paren,
                              render::TextAlign::center_x, render::text_outline);
            bottom_y += 10;
        }

        // Always Show Primary (k344) & Show Grenades in Inventory (k347: 1=Bottom, 2=Top; k348 Color)
        const bool always_primary = ui::cfg_bool("k344");
        const std::size_t show_grens = ui::cfg_index("k347", 0);
        if (always_primary || show_grens != 0) {
            const std::int32_t off_my_wpns = netvars.get_offset(
                engine::fnv1a_str("DT_BaseCombatCharacter"), engine::fnv1a_str("m_hMyWeapons"));
            if (off_my_wpns > 0) {
                const auto* handles = reinterpret_cast<const std::uint32_t*>(
                    reinterpret_cast<const std::uint8_t*>(ent.raw()) + off_my_wpns);
                std::int16_t primary_id = 0;
                std::string gren_str;
                for (int slot = 0; slot < 48; ++slot) {
                    if (handles[slot] == 0xFFFFFFFFu || handles[slot] == 0u) {
                        break;
                    }
                    const sdk::WeaponEntity hw(eng.get_client_entity_from_handle(handles[slot]));
                    if (!hw.valid()) {
                        continue;
                    }
                    const std::int16_t wid = hw.item_definition_index(netvars);
                    if (is_grenade_weapon(wid)) {
                        if (!gren_str.empty()) gren_str += ' ';
                        if (wid == 44) gren_str += "HE";
                        else if (wid == 43) gren_str += "FL";
                        else if (wid == 45) gren_str += "SM";
                        else if (wid == 46 || wid == 48) gren_str += "MO";
                        else if (wid == 47) gren_str += "DC";
                    } else if (primary_id == 0 && wid != def_idx && wid != 42 && wid != 59 &&
                               wid != 49 && wid != 31 && wid < 500 &&
                               (wid == 7 || wid == 8 || wid == 9 || wid == 10 || wid == 11 ||
                                wid == 13 || wid == 14 || wid == 16 || wid == 17 || wid == 19 ||
                                wid == 24 || wid == 25 || wid == 26 || wid == 27 || wid == 28 ||
                                wid == 29 || wid == 33 || wid == 34 || wid == 35 || wid == 38 ||
                                wid == 39 || wid == 40 || wid == 60)) {
                        primary_id = wid;
                    }
                }
                if (always_primary && primary_id != 0) {
                    dl.add_text_small({active_box.x + active_box.w / 2, bottom_y}, wpn_col,
                                      weapon_name_from_id(primary_id), render::TextAlign::center_x,
                                      render::text_outline);
                    bottom_y += 10;
                }
                if (show_grens != 0 && !gren_str.empty()) {
                    const std::int32_t gy = (show_grens == 2) ? (active_box.y - 20) : bottom_y;
                    dl.add_text_small({active_box.x + active_box.w / 2, gy}, ui::cfg_color("k348"),
                                      gren_str.c_str(), render::TextAlign::center_x,
                                      render::text_outline);
                }
            }
        }

        // Flags (k352 — original Primordial: crisp 1px black outline, 9px step, BOT + FT units)
        std::int32_t flag_y = active_box.y;
        const std::int32_t flag_x = active_box.x + active_box.w + 4;
        auto push_flag = [&](const char* txt, render::Color4u8 col) {
            dl.add_text_small({flag_x, flag_y}, col, txt, render::TextAlign::left,
                              render::text_outline);
            flag_y += 9;
        };
        if (has_pinfo && pinfo.fake_player &&
            (ui::cfg_multi("k352", 0) || ui::cfg_multi("k352", 1) || ui::cfg_multi("k352", 10))) {
            push_flag("BOT", flag_col);
        }
        if (ui::cfg_multi("k352", 0)) {
            if (ent.armor(netvars) > 0) {
                push_flag(ent.has_helmet(netvars) ? "HK" : "K", flag_col);
            }
        }
        if (ui::cfg_multi("k352", 1)) {
            char mbuf[24];
            std::snprintf(mbuf, sizeof(mbuf), "$%d", ent.account(netvars));
            push_flag(mbuf, flag_col);
        }
        if (ui::cfg_multi("k352", 4) && ent.has_defuser(netvars)) {
            push_flag("KIT", flag_hl);
        }
        if (ui::cfg_multi("k352", 4) && ent.is_defusing(netvars)) {
            push_flag("DEFUSE", flag_hl);
        }
        if (ui::cfg_multi("k352", 5) && ent.is_scoped(netvars)) {
            push_flag("ZOOM", flag_hl);
        }
        if (ui::cfg_multi("k352", 6) && ent.flash_duration(netvars) > 0.1f) {
            push_flag("BLIND", flag_hl);
        }
        const auto& lag_info = lag_copy[static_cast<std::size_t>(i)];
        if (ui::cfg_multi("k352", 7) && lag_info.valid && lag_info.is_shifting) {
            push_flag("SHIFT", flag_hl);
        }
        if (ui::cfg_multi("k352", 11) && lag_info.valid && lag_info.breaking_lc) {
            push_flag("LC", flag_hl);
        }
        if (ui::cfg_multi("k352", 10)) {
            const float dx = origin.x - local_origin.x;
            const float dy = origin.y - local_origin.y;
            const float dz = origin.z - local_origin.z;
            const int feet =
                static_cast<int>(std::round(std::sqrt(dx * dx + dy * dy + dz * dz) / 12.0f));
            char dbuf[24];
            std::snprintf(dbuf, sizeof(dbuf), "%dFT", feet);
            push_flag(dbuf, flag_col);
        }
        if (ui::cfg_multi("k352", 12) && ent.duck_amount(netvars) > 0.1f &&
            ent.duck_amount(netvars) < 0.9f) {
            push_flag("FD", flag_hl);
        }
    }

    // Local HUD overlays: Anti-Aim manual/desync arrows (k286..k290) & Ragebot crosshair indicators (k43..k46)
    if (local.valid() && local.health(netvars) > 0 && !ui::get_menu_window().is_legit_mode()) {
        const std::int32_t cx = screen_w / 2;
        const std::int32_t cy = screen_h / 2;
        const bool is_scoped = local.is_scoped(netvars);

        if (ui::cfg_key_active("k264") && (!is_scoped || ui::cfg_bool("k290"))) {
            if (ui::cfg_bool("k286")) {
                const std::int32_t mdir = anti_aim::get_manual_direction();
                const render::Color4u8 mcol = ui::cfg_color("k287");
                const render::Color4u8 dim_bg{20, 20, 20, 120};
                // Left arrow (1)
                dl.add_triangle_filled({cx - 56, cy}, {cx - 44, cy - 6}, {cx - 44, cy + 6},
                                       mdir == 1 ? mcol : dim_bg);
                // Right arrow (3)
                dl.add_triangle_filled({cx + 56, cy}, {cx + 44, cy - 6}, {cx + 44, cy + 6},
                                       mdir == 3 ? mcol : dim_bg);
                // Back arrow (2)
                dl.add_triangle_filled({cx, cy + 56}, {cx - 6, cy + 44}, {cx + 6, cy + 44},
                                       mdir == 2 ? mcol : dim_bg);
            }
            if (ui::cfg_bool("k288")) {
                const std::int32_t dside = anti_aim::get_desync_side();
                const render::Color4u8 dcol = ui::cfg_color("k289");
                if (dside < 0) {
                    dl.add_filled_rect({cx - 39, cy - 6}, {2, 12}, dcol);
                } else if (dside > 0) {
                    dl.add_filled_rect({cx + 37, cy - 6}, {2, 12}, dcol);
                }
            }
        }

        const bool show_selection = ui::cfg_bool("k45");
        const bool show_always = ui::cfg_bool("k46");
        const auto check_ind_bind = [show_always](std::string_view key) noexcept -> bool {
            if (!ui::cfg_key_active(key)) {
                return false;
            }
            return show_always || !ui::cfg_key_is_always_on(key);
        };

        const sdk::WeaponEntity local_wpn(
            eng.get_client_entity_from_handle(local.active_weapon_handle(netvars)));
        const std::int16_t local_wpn_id =
            local_wpn.valid() ? local_wpn.item_definition_index(netvars) : 0;
        const std::string rpfx(rage::aimbot::weapon_config_prefix(local_wpn_id));

        std::int32_t ind_y = cy + static_cast<std::int32_t>(ui::cfg_float("k44", 20.0f));
        const render::Color4u8 accent = ui::cfg_color("k527");
        const render::Color4u8 ok_col{140, 230, 110, 255};
        const render::Color4u8 inactive_col{120, 120, 120, 255};
        auto draw_ch_ind = [&](const std::string& label, render::Color4u8 col) {
            dl.add_text_hud({cx, ind_y}, col, label, render::TextAlign::center_x,
                            render::text_dropshadow);
            ind_y += 12;
        };

        if (ui::cfg_multi("k43", 0) && check_ind_bind("k35")) {
            draw_ch_ind("hide", accent);
        }
        if (ui::cfg_multi("k43", 1) && check_ind_bind("k28")) {
            const bool fakeducking = engine::exploits::is_fakeducking();
            const bool dont_use = ui::cfg_key_active("k30");
            const std::int32_t charged = engine::exploits::get_charged_ticks();
            const std::int32_t desired = engine::exploits::get_desired_shift();
            const bool ready = !fakeducking && !dont_use && desired > 0 && charged >= desired;
            draw_ch_ind("dt", ready ? accent : inactive_col);
        }
        if (ui::cfg_multi("k43", 2) && check_ind_bind("k18")) {
            draw_ch_ind("dormant", accent);
        }
        if (ui::cfg_multi("k43", 3) && check_ind_bind("k12")) {
            draw_ch_ind("peek", accent);
        }
        if (ui::cfg_multi("k43", 4) && check_ind_bind(rpfx + "_lsk")) {
            draw_ch_ind("lethal", ok_col);
        }
        if (ui::cfg_multi("k43", 5) && check_ind_bind(rpfx + "_ospk")) {
            draw_ch_ind("safe", accent);
        }
        if (ui::cfg_multi("k43", 6) && check_ind_bind(rpfx + "_oblk")) {
            draw_ch_ind("body lean", accent);
        }
        if (ui::cfg_multi("k43", 7) && check_ind_bind(rpfx + "_odmgk")) {
            if (show_selection) {
                const int dmg = static_cast<int>(std::lround(ui::cfg_float(rpfx + "_odmg", 40.0f)));
                if (dmg > 100) {
                    draw_ch_ind("dmg: hp+" + std::to_string(dmg - 100), accent);
                } else {
                    draw_ch_ind("dmg: " + std::to_string(dmg), accent);
                }
            } else {
                draw_ch_ind("dmg", accent);
            }
        }
        if (ui::cfg_multi("k43", 8) && check_ind_bind(rpfx + "_ohck")) {
            if (show_selection) {
                const int hc = static_cast<int>(std::lround(ui::cfg_float(rpfx + "_ohc", 70.0f)));
                draw_ch_ind("hc: " + std::to_string(hc) + "%", accent);
            } else {
                draw_ch_ind("hc", accent);
            }
        }
        if (ui::cfg_multi("k43", 9) && check_ind_bind(rpfx + "_ohbk")) {
            draw_ch_ind("hitbox", accent);
        }
    }
}

// Reconstructed from primordial.bin sub_401F6800 / sub_401F84D0 / sub_401F91A0.
bool on_draw_model_execute(void* model_render, void* ctx, const void* state, const void* info_ptr,
                           void* bone_to_world, DrawModelExecuteFn orig_fn) noexcept {
    if (!model_render || !info_ptr || !orig_fn || !g_material_system) {
        return false;
    }
    if (g_in_post_screen_effects.load(std::memory_order_acquire)) {
        return false;
    }
    thread_local bool s_in_chams_draw = false;
    if (s_in_chams_draw) {
        return false;
    }
    struct ScopedDrawGuard {
        bool& active;
        explicit ScopedDrawGuard(bool& flag) noexcept : active(flag) { active = true; }
        ~ScopedDrawGuard() { active = false; }
    } draw_guard(s_in_chams_draw);

    const auto* info = static_cast<const ModelRenderInfo*>(info_ptr);
    if (!info->model || (info->flags & 0x40000000) != 0) {
        return false;
    }
    const char* name = get_model_name(info->model);
    if (!name || name[0] == '\0') {
        name = info->model->name;
    }
    if (!name || name[0] == '\0') {
        return false;
    }

    auto apply_profile_chams = [&](const ui::ModelChamsProfile& prof, bool allow_xqz,
                                   float alpha_mul,
                                   void* custom_bones = nullptr) -> bool {
        if (!prof.enabled || prof.style == 0) {
            return false;
        }
        void* draw_bones = custom_bones ? custom_bones : bone_to_world;
        const float refl = prof.reflectivity * 0.01f;
        const float pearl = prof.pearlescence * 0.01f;
        const float shine = prof.shine * 0.01f;
        const float rim = prof.rim * 0.01f;
        const bool simple_tex =
            (prof.style == 1) && (pearl == 0.0f && shine == 0.0f && rim == 0.0f);

        void* mat = chams_material_for_style(prof.style, simple_tex);
        if (!mat) {
            return false;
        }

        // Exact Textured shader var modulation from primordial.bin sub_401F6800:
        if (prof.style == 1) {
            if (void* v = mat_find_var(mat, "$envmaptint")) {
                matvar_set_vec3(v, (prof.refl_color.r / 255.0f) * refl,
                                (prof.refl_color.g / 255.0f) * refl,
                                (prof.refl_color.b / 255.0f) * refl);
            }
            if (void* v = mat_find_var(mat, "$pearlescent")) {
                matvar_set_float(v, pearl * 30.0f);
            }
            if (void* v = mat_find_var(mat, "$phongboost")) {
                matvar_set_vec3(v, shine, shine, shine);
            }
            if (void* v = mat_find_var(mat, "$phongtint")) {
                matvar_set_vec3(v, prof.shine_color.r / 255.0f, prof.shine_color.g / 255.0f,
                                prof.shine_color.b / 255.0f);
            }
            if (void* v = mat_find_var(mat, "$rimlightboost")) {
                matvar_set_float(v, rim);
            }
        }

        const auto draw_layer = [&](render::Color4u8 c, bool ignorez) {
            const float r = c.r / 255.0f;
            const float g = c.g / 255.0f;
            const float b = c.b / 255.0f;
            const float a = (c.a / 255.0f) * alpha_mul;

            mat_set_flag(mat, kMatVarIgnoreZ, ignorez);
            mat_set_flag(mat, kMatVarZNearer, ignorez);
            mat_set_color(mat, r, g, b);
            mat_set_alpha(mat, a);
            render_view_set_color(r, g, b);
            render_view_set_blend(a);
            if (prof.style > 2) {
                if (void* v = mat_find_var(mat, "$envmaptint")) {
                    matvar_set_vec3(v, r, g, b);
                }
            }
            model_render_override(model_render, mat);
            orig_fn(model_render, ctx, state, info_ptr, draw_bones);

            // Optional Glow Overlay pass (sub_401F6800: allowed on Textured/Flat/Bubble/Glass/Chrome/Swish)
            if (prof.style != 3 && prof.glow_overlay && g_chams_mats.contour_glow) {
                void* ov = g_chams_mats.contour_glow;
                const float gr = prof.glow_ov_color.r / 255.0f;
                const float gg = prof.glow_ov_color.g / 255.0f;
                const float gb = prof.glow_ov_color.b / 255.0f;
                const float ga = (prof.glow_ov_color.a / 255.0f) * alpha_mul;
                mat_set_flag(ov, kMatVarIgnoreZ, ignorez);
                mat_set_flag(ov, kMatVarZNearer, ignorez);
                if (void* v = mat_find_var(ov, "$envmaptint")) {
                    matvar_set_vec3(v, gr, gg, gb);
                }
                render_view_set_color(gr, gg, gb);
                render_view_set_blend(ga);
                model_render_override(model_render, ov);
                orig_fn(model_render, ctx, state, info_ptr, draw_bones);
                mat_set_flag(ov, kMatVarIgnoreZ, false);
                mat_set_flag(ov, kMatVarZNearer, false);
            }
        };

        if (allow_xqz && prof.xqz) {
            draw_layer(prof.xqz_color, true);
        }
        draw_layer(prof.color, false);

        mat_set_flag(mat, kMatVarIgnoreZ, false);
        mat_set_flag(mat, kMatVarZNearer, false);
        model_render_override(model_render, nullptr);
        render_view_set_color(1.0f, 1.0f, 1.0f);
        render_view_set_blend(1.0f);
        return true;
    };

    const auto& eng = engine::get_engine();
    const auto& netvars = engine::get_netvars();

    // 1. Player & Ragdoll Chams (sub_401F84D0 / sub_401F6800)
    if (std::strstr(name, "models/player") != nullptr &&
        std::strstr(name, "shadow") == nullptr) {
        const std::int32_t local_idx = eng.get_local_player();
        const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
        const sdk::PlayerEntity ent(eng.get_client_entity(info->entity_index));
        if (local.valid() && ent.valid()) {
            const engine::ClientClass* cc = ent.client_class();
            const bool is_ragdoll =
                (cc && cc->network_name && std::strcmp(cc->network_name, "CCSRagdoll") == 0);
            if (is_ragdoll) {
                const sdk::PlayerEntity owner(
                    eng.get_client_entity_from_handle(ent.ragdoll_player_handle(netvars)));
                if (owner.valid() && owner.team(netvars) != local.team(netvars)) {
                    // Enemy -> Ragdoll is type index 4
                    if (apply_profile_chams(ui::get_model_chams_profile(1, 4), true, 1.0f)) {
                        return true;
                    }
                }
            } else if (info->entity_index >= 1 && info->entity_index <= 64) {
                const bool is_local = (info->entity_index == local_idx);
                const bool is_enemy = (!is_local && ent.team(netvars) != local.team(netvars));
                const std::size_t team_idx = is_local ? 0 : (is_enemy ? 1 : 2);
                float alpha_mul = 1.0f;
                if (is_local && local.is_scoped(netvars)) {
                    alpha_mul =
                        std::clamp(1.0f - ui::cfg_float("k425", 50.0f) / 100.0f, 0.1f, 1.0f);
                }
                if (is_local) {
                    const ui::ModelChamsProfile desync_prof = ui::get_model_chams_profile(0, 2);
                    if (desync_prof.enabled && desync_prof.style != 0) {
                        const core::Vec3 fake_origin =
                            ui::cfg_bool("k374")
                                ? ent.abs_origin()
                                : animation::get_local_snapshot().sent_origin;
                        animation::BoneMatrixArray fake_bones{};
                        if (animation::copy_local_fake_bones_at_origin(fake_origin,
                                                                       fake_bones)) {
                            apply_profile_chams(desync_prof, false, alpha_mul, fake_bones.data());
                        }
                    }
                } else if (is_enemy) {
                    const ui::ModelChamsProfile hist_prof = ui::get_model_chams_profile(1, 2);
                    if (hist_prof.enabled && hist_prof.style != 0) {
                        if (const auto query = g_backtrack_query.load(std::memory_order_acquire)) {
                            BacktrackBoneRecord bt{};
                            if (query(info->entity_index, bt) && bt.bones && bt.count > 0) {
                                apply_profile_chams(
                                    hist_prof, true, 1.0f,
                                    const_cast<core::Matrix3x4*>(bt.bones));
                            }
                        }
                    }

                    const ui::ModelChamsProfile hit_prof = ui::get_model_chams_profile(1, 3);
                    if (hit_prof.enabled && hit_prof.style != 0) {
                        const double cur_t = now_sec();
                        const double expiry =
                            std::clamp(static_cast<double>(ui::cfg_float("k376", 2.0f)), 0.5, 10.0);
                        std::vector<HitModelRecord> to_draw;
                        {
                            std::scoped_lock lock(g_events_mtx);
                            while (!g_hit_models.empty() &&
                                   (cur_t - g_hit_models.front().time_sec) > expiry) {
                                g_hit_models.pop_front();
                            }
                            for (const auto& hr : g_hit_models) {
                                if (hr.entity_index == info->entity_index &&
                                    (cur_t - hr.time_sec) <= expiry) {
                                    to_draw.push_back(hr);
                                }
                            }
                        }
                        for (auto& hr : to_draw) {
                            const float fade = std::clamp(
                                static_cast<float>(1.0 - (cur_t - hr.time_sec) / expiry),
                                0.05f, 1.0f);
                            apply_profile_chams(hit_prof, true, fade, hr.bones.data());
                        }
                    }
                }
                if (apply_profile_chams(ui::get_model_chams_profile(team_idx, 0), !is_local,
                                        alpha_mul)) {
                    return true;
                }
                if (is_local && alpha_mul < 0.99f) {
                    render_view_set_blend(alpha_mul);
                    orig_fn(model_render, ctx, state, info_ptr, bone_to_world);
                    render_view_set_blend(1.0f);
                    return true;
                }
            }
        }
    }

    // 2. Player Attachment Chams (held/holstered weapons, C4, defuser, wearables: type index 1)
    if (void* owner_raw = resolve_attachment_owner(eng, netvars, info, state, name)) {
        const std::int32_t local_idx = eng.get_local_player();
        const sdk::PlayerEntity local(eng.get_client_entity(local_idx));
        if (local.valid()) {
            const sdk::PlayerEntity owner(owner_raw);
            const bool is_local = (owner_raw == local.raw());
            const bool is_enemy = (!is_local && owner.team(netvars) != local.team(netvars));
            const std::size_t team_idx = is_local ? 0 : (is_enemy ? 1 : 2);
            float alpha_mul = 1.0f;
            if (is_local && local.is_scoped(netvars)) {
                alpha_mul =
                    std::clamp(1.0f - ui::cfg_float("k425", 50.0f) / 100.0f, 0.1f, 1.0f);
            }
            if (apply_profile_chams(ui::get_model_chams_profile(team_idx, 1), !is_local,
                                    alpha_mul)) {
                return true;
            }
            if (is_local && alpha_mul < 0.99f) {
                render_view_set_blend(alpha_mul);
                orig_fn(model_render, ctx, state, info_ptr, bone_to_world);
                render_view_set_blend(1.0f);
                return true;
            }
        }
    }

    auto apply_viewmodel_chams = [&](std::size_t style, render::Color4u8 c,
                                     render::Color4u8 glow_col, float see_through_pct,
                                     float fracture_pct) -> bool {
        if (style == 0) {
            return false;
        }
        void* mat = chams_material_for_style(style, style == 1);
        if (!mat) {
            return false;
        }
        const float a = (c.a / 255.0f) * (1.0f - std::clamp(see_through_pct / 100.0f, 0.0f, 0.95f));
        const float r = c.r / 255.0f;
        const float g = c.g / 255.0f;
        const float b = c.b / 255.0f;

        mat_set_flag(mat, kMatVarIgnoreZ, false);
        mat_set_flag(mat, kMatVarZNearer, false);
        mat_set_color(mat, r, g, b);
        mat_set_alpha(mat, a);
        render_view_set_color(r, g, b);
        render_view_set_blend(a);
        if (style > 2) {
            if (void* v = mat_find_var(mat, "$envmaptint")) {
                matvar_set_vec3(v, r, g, b);
            }
            if (fracture_pct > 0.1f) {
                if (void* v = mat_find_var(mat, "$refractamount")) {
                    matvar_set_float(v, std::clamp(fracture_pct * 0.01f, 0.0f, 1.0f));
                }
            }
        }
        model_render_override(model_render, mat);
        orig_fn(model_render, ctx, state, info_ptr, bone_to_world);

        // If Glow style (3) selected and glow color provided, render glow pass too (sub_401F91A0)
        if (style == 3 && g_chams_mats.contour_glow && glow_col.a > 0) {
            void* ov = g_chams_mats.contour_glow;
            const float gr = glow_col.r / 255.0f;
            const float gg = glow_col.g / 255.0f;
            const float gb = glow_col.b / 255.0f;
            const float ga = glow_col.a / 255.0f;
            mat_set_flag(ov, kMatVarIgnoreZ, false);
            if (void* v = mat_find_var(ov, "$envmaptint")) {
                matvar_set_vec3(v, gr, gg, gb);
            }
            render_view_set_color(gr, gg, gb);
            render_view_set_blend(ga);
            model_render_override(model_render, ov);
            orig_fn(model_render, ctx, state, info_ptr, bone_to_world);
        }

        model_render_override(model_render, nullptr);
        render_view_set_color(1.0f, 1.0f, 1.0f);
        render_view_set_blend(1.0f);
        return true;
    };

    // 3. Arm Chams (k428 Style, k429 Glow Color, k430 Color, k431 Fracture, k432 See-Through)
    if (std::strstr(name, "v_models/arms") != nullptr ||
        std::strstr(name, "v_sleeve") != nullptr) {
        if (apply_viewmodel_chams(ui::cfg_index("k428", 0), ui::cfg_color("k430"),
                                  ui::cfg_color("k429"), ui::cfg_float("k432", 0.0f),
                                  ui::cfg_float("k431", 0.0f))) {
            return true;
        }
    }

    // 4. Viewmodel Weapon Chams (k433 Style, k434 Glow Color, k435 Color, k436 Fracture, k437 See-Through)
    if (std::strstr(name, "weapons/v_") != nullptr && std::strstr(name, "arms") == nullptr &&
        std::strstr(name, "v_sleeve") == nullptr) {
        if (apply_viewmodel_chams(ui::cfg_index("k433", 0), ui::cfg_color("k435"),
                                  ui::cfg_color("k434"), ui::cfg_float("k437", 0.0f),
                                  ui::cfg_float("k436", 0.0f))) {
            return true;
        }
    }

    return false;
}

} // namespace primordial::visuals
