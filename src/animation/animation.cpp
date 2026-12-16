#include "primordial/animation/animation.hpp"

#include "primordial/engine/cvar.hpp"
#include "primordial/engine/exploits.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/engine/pattern_scan.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace primordial::animation {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

// Verified signatures from CS:GO 1.38.8.1 client.dll via IDA make_signature (all unique: true).
constexpr const char* kSigDoProceduralFootPlant =
    "55 8B EC 83 E4 F8 81 EC FC 00 00 00 53 56 8B F1"; // 0x103E8EA0
constexpr const char* kSigUpdateClientSideAnimation =
    "55 8B EC 51 56 8B F1 80 BE ? ? ? ? 00 74 ? 8B 06"; // 0x103E7A80
constexpr const char* kSigAnimStateUpdate =
    "55 8B EC 83 E4 F8 83 EC 18 56 57 8B F9 F3 0F 11 54 24"; // 0x1043E9E0
constexpr const char* kSigSetupBones =
    "55 8B EC 56 8B F1 51 8D 4E"; // 0x103E8480 (C_CSPlayer::SetupBones, IClientRenderable[13])
constexpr const char* kSigSetAbsOrigin =
    "55 8B EC 83 E4 F8 51 53 56 57 8B F1 E8 ? ? ? ? 8B 7D"; // 0x101EA790
constexpr const char* kSigSetAbsAngles =
    "55 8B EC 83 E4 F8 83 EC 64 53 56 57 8B F1"; // 0x101EA950
constexpr const char* kSigAttachmentHelper =
    "55 8B EC 83 EC 48 53 8B 5D"; // 0x101D1BA0

using DoProceduralFootPlantFn = void(__thiscall*)(void*, void*, void*, void*, void*, void*, void*);
using UpdateClientSideAnimFn = void(__thiscall*)(void*);
using SetupBonesFn = bool(__thiscall*)(void* renderable, core::Matrix3x4* out, std::int32_t max_bones,
                                       std::int32_t bone_mask, float cur_time);
using SetAbsOriginFn = void(__thiscall*)(void* entity, const core::Vec3& origin);
using SetAbsAnglesFn = void(__thiscall*)(void* entity, const core::Vec3& angles);
using AttachmentHelperFn = void(__thiscall*)(void* entity, const void* studio_hdr);

const engine::EngineClient* g_engine = nullptr;
const engine::NetvarManager* g_netvars = nullptr;
const engine::EnginePrediction* g_prediction = nullptr;

DoProceduralFootPlantFn g_orig_foot_plant = nullptr;
UpdateClientSideAnimFn g_orig_update_client_side_anim = nullptr;
SetupBonesFn g_orig_setup_bones = nullptr;

std::uintptr_t g_animstate_update_addr = 0;
SetAbsOriginFn g_set_abs_origin = nullptr;
SetAbsAnglesFn g_set_abs_angles = nullptr;
AttachmentHelperFn g_attachment_helper = nullptr;

std::int32_t g_pose_param_offset = kOffPoseParameters;
std::int32_t g_spawn_time_offset = 0x103C0;
bool g_initialized = false;
bool g_allow_internal_anim_update = false;
EnemyBonesQueryFn g_enemy_bones_query = nullptr;

LocalAnimSnapshot g_local_snapshot{};
bool g_real_state_init = false;
CSGOPlayerAnimState g_real_anim_state{};
AnimLayerArray g_real_layers{};
PoseParamArray g_real_poses{};
float g_last_built_duck = 0.0f;
bool g_last_built_on_ground = true;

bool g_fake_state_init = false;
CSGOPlayerAnimState g_fake_anim_state{};
AnimLayerArray g_fake_layers{};
PoseParamArray g_fake_poses{};
float g_last_fake_sim_time = 0.0f;
core::Vec3 g_last_fake_origin{};

[[nodiscard]] bool is_server_driven_overlay(std::size_t idx) noexcept {
    // Verified in CS:GO 1.38.8.1 client.dll CCSGOPlayerAnimState::SetUpMovement (0x10440CF0) &
    // Skeet restricted_player_command_layers.cpp: SetUpMovement drives layers 4/5/6/7 on client once
    // sequence is seeded; preserve server/event overlays WEAPON_ACTION(1), RECROUCH(2), and 8..10.
    return idx == 1 || idx == 2 || idx == 8 || idx == 9 || idx == 10;
}

void merge_overlays(AnimationLayer* dst, const AnimationLayer* client_src,
                    const AnimationLayer* server_src, std::int32_t count) noexcept {
    const std::size_t n = static_cast<std::size_t>(std::clamp(count, 0, static_cast<std::int32_t>(kMaxAnimLayers)));
    for (std::size_t i = 0; i < n; ++i) {
        dst[i] = is_server_driven_overlay(i) ? server_src[i] : client_src[i];
    }
}

[[nodiscard]] std::int32_t compute_move_state(std::uint32_t buttons) noexcept {
    // Matches Skeet local_movement.cpp:22-35 & CS:GO movement_button_state.
    const bool fwd = (buttons & 8u) != 0;
    const bool back = (buttons & 16u) != 0;
    const bool left = (buttons & 0x200u) != 0;
    const bool right = (buttons & 0x400u) != 0;
    if (!(buttons & 0x1618u)) {
        return 0;
    }
    if (fwd && back) {
        if ((left && right) || (!left && !right)) {
            return 0;
        }
    } else if (left && right) {
        if (!fwd && !back) {
            return 0;
        }
    }
    return (buttons & 0x20000u) ? 1 : 2;
}

[[nodiscard]] bool compute_strafing(const CSGOPlayerAnimState* state, std::uint32_t buttons,
                                    const core::Vec3& velocity) noexcept {
    // Matches CS:GO server.dll 0x104B1C00 & Skeet local_animation_strafe.cpp:19-67.
    if (!state || !(buttons & 0x618u)) {
        return false;
    }
    const float walk_fraction = state->speed_as_portion_of_walk_top_speed;
    if (walk_fraction < 0.65f) {
        return false;
    }
    const float vel_len = std::hypot(velocity.x, velocity.y);
    if (vel_len < 1.0f) {
        return false;
    }
    const float nx = velocity.x / vel_len;
    const float ny = velocity.y / vel_len;
    const float rad = state->goal_feet_yaw * (kPi / 180.0f);
    const float fx = std::cos(rad);
    const float fy = std::sin(rad);
    const float rx = fy;
    const float ry = -fx;
    const float dot_fwd = nx * fx + ny * fy;
    const float dot_right = nx * rx + ny * ry;
    if ((buttons & 0x200u) && walk_fraction >= 0.73f && dot_right > 0.63f) {
        return true;
    }
    if ((buttons & 0x400u) && walk_fraction >= 0.73f && dot_right < -0.63f) {
        return true;
    }
    if ((buttons & 0x010u) && walk_fraction >= 0.65f && dot_fwd > 0.55f) {
        return true;
    }
    if ((buttons & 0x008u) && walk_fraction >= 0.65f && dot_fwd < -0.55f) {
        return true;
    }
    return false;
}

[[nodiscard]] bool is_valid_bone_matrix(const core::Matrix3x4& mat) noexcept {
    return mat.m[0][0] != 0.0f || mat.m[0][1] != 0.0f || mat.m[0][2] != 0.0f ||
           mat.m[1][0] != 0.0f || mat.m[1][1] != 0.0f || mat.m[1][2] != 0.0f ||
           mat.m[2][0] != 0.0f || mat.m[2][1] != 0.0f || mat.m[2][2] != 0.0f;
}

[[nodiscard]] float normalize_yaw(float yaw) noexcept {
    if (!std::isfinite(yaw)) {
        return 0.0f;
    }
    yaw = std::fmod(yaw, 360.0f);
    if (yaw > 180.0f) {
        yaw -= 360.0f;
    } else if (yaw < -180.0f) {
        yaw += 360.0f;
    }
    return yaw;
}

[[nodiscard]] float angle_diff(float dst, float src) noexcept {
    return normalize_yaw(dst - src);
}

[[nodiscard]] float remap_val_clamped(float val, float a, float b, float c, float d) noexcept {
    if (a == b) {
        return (val - b) < 0.0f ? c : d;
    }
    const float t = std::clamp((val - a) / (b - a), 0.0f, 1.0f);
    return c + (d - c) * t;
}

[[nodiscard]] void* get_studio_hdr(const sdk::PlayerEntity& player) noexcept {
    if (!player.valid()) {
        return nullptr;
    }
    // C_BaseAnimating::GetModelPtr() -> *(player + 0x2950) on CS:GO 1.38.8.1 (0x101D3140: v5+2643*4-4 = +0x2948/+0x2950).
    // Verified in 0x101D3140: v5 = player + 4, v5 + 2643*4 = player + 0x2950 (m_pStudioHdr).
    void* hdr = *reinterpret_cast<void* const*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + 0x2950);
    return hdr;
}

[[nodiscard]] core::Vec3 get_abs_angles(const sdk::PlayerEntity& player) noexcept {
    if (!player.valid()) {
        return {};
    }
    void** vtable = *reinterpret_cast<void***>(player.raw());
    if (!vtable || !vtable[11]) {
        return {};
    }
    using Fn = const core::Vec3&(__thiscall*)(void*);
    return reinterpret_cast<Fn>(vtable[11])(player.raw());
}

void shift_bones_by_origin(BoneMatrixArray& bones, const core::Vec3& delta) noexcept {
    for (auto& mat : bones) {
        if (is_valid_bone_matrix(mat)) {
            mat.m[0][3] += delta.x;
            mat.m[1][3] += delta.y;
            mat.m[2][3] += delta.z;
        }
    }
}

void __fastcall hk_do_procedural_foot_plant(void* /*ecx*/, void* /*edx*/, void* /*a2*/,
                                            void* /*a3*/, void* /*a4*/, void* /*a5*/,
                                            void* /*a6*/, void* /*a7*/) {
    // Matches 0x4021AB70 (nullsub_40): disable procedural foot-plant IK leg twitch.
}

void __fastcall hk_update_client_side_animation(void* ecx, void* /*edx*/) {
    if (!g_orig_update_client_side_anim) {
        return;
    }
    if (g_allow_internal_anim_update || !g_engine || !g_netvars) {
        g_orig_update_client_side_anim(ecx);
        return;
    }
    const sdk::PlayerEntity player(ecx);
    if (!player.valid()) {
        g_orig_update_client_side_anim(ecx);
        return;
    }
    const std::int32_t local_idx = g_engine->get_local_player();
    if (player.entindex() == local_idx) {
        // Matches 0x40216440: block unguarded client-side anim updates on local player once snapshot is live.
        if (g_local_snapshot.valid) {
            return;
        }
    } else {
        // Matches 0x40216440: remote player animations are driven per-record by Anim/Lagcomp.
        const std::int32_t local_team = [&]() noexcept -> std::int32_t {
            const sdk::PlayerEntity local(g_engine->get_client_entity(local_idx));
            return local.valid() ? local.team(*g_netvars) : 0;
        }();
        if (!player.dormant() && player.health(*g_netvars) > 0 &&
            player.team(*g_netvars) != local_team) {
            return;
        }
    }
    g_orig_update_client_side_anim(ecx);
}

bool __fastcall hk_setup_bones(void* renderable, void* /*edx*/, core::Matrix3x4* out,
                               std::int32_t max_bones, std::int32_t bone_mask,
                               float cur_time) {
    if (!g_orig_setup_bones) {
        return false;
    }
    if (g_allow_internal_anim_update || !renderable || !g_engine || !g_netvars) {
        return g_orig_setup_bones(renderable, out, max_bones, bone_mask, cur_time);
    }

    const sdk::PlayerEntity player(reinterpret_cast<std::uint8_t*>(renderable) - 0x4);
    if (!player.valid() || player.dormant()) {
        return g_orig_setup_bones(renderable, out, max_bones, bone_mask, cur_time);
    }

    const std::int32_t local_idx = g_engine->get_local_player();
    if (player.entindex() == local_idx && g_local_snapshot.valid &&
        player.health(*g_netvars) > 0) {
        // Matches 0x4021AFD0 / 0x401F9F50: serve origin-shifted cached real bones for local player.
        BoneMatrixArray shifted{};
        if (copy_local_real_bones_at_origin(player.abs_origin(), shifted)) {
            if (out && max_bones > 0) {
                const std::int32_t copy_count =
                    std::min<std::int32_t>(max_bones, static_cast<std::int32_t>(kMaxBones));
                std::memcpy(out, shifted.data(),
                            static_cast<std::size_t>(copy_count) * sizeof(core::Matrix3x4));
            } else {
                apply_bone_cache(player, shifted);
            }
        }
        return true;
    }

    if (player.entindex() != local_idx && g_enemy_bones_query &&
        player.health(*g_netvars) > 0) {
        BoneMatrixArray enemy_bones{};
        if (g_enemy_bones_query(player.entindex(), player.abs_origin(), bone_mask, enemy_bones)) {
            if (out && max_bones > 0) {
                const std::int32_t copy_count =
                    std::min<std::int32_t>(max_bones, static_cast<std::int32_t>(kMaxBones));
                std::memcpy(out, enemy_bones.data(),
                            static_cast<std::size_t>(copy_count) * sizeof(core::Matrix3x4));
            } else {
                apply_bone_cache(player, enemy_bones);
            }
            return true;
        }
    }

    return g_orig_setup_bones(renderable, out, max_bones, bone_mask, cur_time);
}

} // namespace

bool initialize(engine::HookManager& hooks, const engine::EngineClient& eng,
                const engine::NetvarManager& netvars,
                const engine::EnginePrediction& pred) noexcept {
    if (g_initialized) {
        return true;
    }

    g_engine = &eng;
    g_netvars = &netvars;
    g_prediction = &pred;

    if (const std::int32_t pose_off = netvars.get_offset(
            engine::fnv1a_str("DT_BaseAnimating"), engine::fnv1a_str("m_flPoseParameter"));
        pose_off > 0) {
        g_pose_param_offset = pose_off;
    }
    if (const std::int32_t dead_off = netvars.get_offset(
            engine::fnv1a_str("DT_CSPlayer"), engine::fnv1a_str("m_flHealthShotBoostExpirationTime"));
        dead_off > 0) {
        // m_flSpawnTime sits right at dead_off - 0x0C in CS:GO 1.38.8.1 (0x103C0).
        g_spawn_time_offset = dead_off - 0x0C;
    }

    g_animstate_update_addr = engine::find_pattern("client.dll", kSigAnimStateUpdate);
    g_set_abs_origin = reinterpret_cast<SetAbsOriginFn>(
        engine::find_pattern("client.dll", kSigSetAbsOrigin));
    g_set_abs_angles = reinterpret_cast<SetAbsAnglesFn>(
        engine::find_pattern("client.dll", kSigSetAbsAngles));
    g_attachment_helper = reinterpret_cast<AttachmentHelperFn>(
        engine::find_pattern("client.dll", kSigAttachmentHelper));

    if (const std::uintptr_t foot_plant =
            engine::find_pattern("client.dll", kSigDoProceduralFootPlant);
        foot_plant != 0) {
        hooks.add_hook("C_BaseAnimating::DoProceduralFootPlant",
                       reinterpret_cast<void*>(foot_plant),
                       reinterpret_cast<void*>(&hk_do_procedural_foot_plant),
                       reinterpret_cast<void**>(&g_orig_foot_plant));
    }

    if (const std::uintptr_t ucsa =
            engine::find_pattern("client.dll", kSigUpdateClientSideAnimation);
        ucsa != 0) {
        hooks.add_hook("C_CSPlayer::UpdateClientSideAnimation",
                       reinterpret_cast<void*>(ucsa),
                       reinterpret_cast<void*>(&hk_update_client_side_animation),
                       reinterpret_cast<void**>(&g_orig_update_client_side_anim));
    }

    if (const std::uintptr_t setup_bones =
            engine::find_pattern("client.dll", kSigSetupBones);
        setup_bones != 0) {
        hooks.add_hook("C_CSPlayer::SetupBones", reinterpret_cast<void*>(setup_bones),
                       reinterpret_cast<void*>(&hk_setup_bones),
                       reinterpret_cast<void**>(&g_orig_setup_bones));
    }

    reset();
    g_initialized = true;
    return true;
}

void shutdown() noexcept {
    reset();
    g_engine = nullptr;
    g_netvars = nullptr;
    g_prediction = nullptr;
    g_orig_foot_plant = nullptr;
    g_orig_update_client_side_anim = nullptr;
    g_orig_setup_bones = nullptr;
    g_animstate_update_addr = 0;
    g_set_abs_origin = nullptr;
    g_set_abs_angles = nullptr;
    g_attachment_helper = nullptr;
    g_initialized = false;
}

void reset() noexcept {
    std::memset(&g_local_snapshot, 0, sizeof(g_local_snapshot));
    std::memset(&g_real_anim_state, 0, sizeof(g_real_anim_state));
    std::memset(&g_real_layers, 0, sizeof(g_real_layers));
    std::memset(&g_real_poses, 0, sizeof(g_real_poses));
    std::memset(&g_fake_anim_state, 0, sizeof(g_fake_anim_state));
    std::memset(&g_fake_layers, 0, sizeof(g_fake_layers));
    std::memset(&g_fake_poses, 0, sizeof(g_fake_poses));
    g_real_state_init = false;
    g_fake_state_init = false;
    g_last_built_duck = 0.0f;
    g_last_built_on_ground = true;
    g_last_fake_sim_time = 0.0f;
    g_last_fake_origin = {};
    g_allow_internal_anim_update = false;
}

void set_enemy_bones_query(EnemyBonesQueryFn fn) noexcept {
    g_enemy_bones_query = fn;
}

void set_allow_internal_anim_update(bool allow) noexcept {
    g_allow_internal_anim_update = allow;
}

bool is_internal_anim_update_allowed() noexcept {
    return g_allow_internal_anim_update;
}

CSGOPlayerAnimState* get_anim_state(const sdk::PlayerEntity& player) noexcept {
    if (!player.valid()) {
        return nullptr;
    }
    return *reinterpret_cast<CSGOPlayerAnimState* const*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + kOffAnimStatePtr);
}

AnimationLayer* get_anim_overlays(const sdk::PlayerEntity& player,
                                  std::int32_t* out_count) noexcept {
    if (out_count) {
        *out_count = 0;
    }
    if (!player.valid()) {
        return nullptr;
    }
    const auto* base = reinterpret_cast<const std::uint8_t*>(player.raw());
    auto* layers = *reinterpret_cast<AnimationLayer* const*>(base + kOffAnimOverlayBase);
    const std::int32_t count = *reinterpret_cast<const std::int32_t*>(base + kOffAnimOverlayCount);
    if (!layers || count <= 0) {
        return nullptr;
    }
    if (out_count) {
        *out_count = std::min<std::int32_t>(count, static_cast<std::int32_t>(kMaxAnimLayers));
    }
    return layers;
}

float* get_pose_parameters(const sdk::PlayerEntity& player) noexcept {
    if (!player.valid() || g_pose_param_offset <= 0) {
        return nullptr;
    }
    return reinterpret_cast<float*>(
        reinterpret_cast<std::uint8_t*>(player.raw()) + g_pose_param_offset);
}

void invalidate_bone_cache(const sdk::PlayerEntity& player) noexcept {
    if (!player.valid()) {
        return;
    }
    // Matches 0x4047F5C0: m_flLastBoneSetupTime = -FLT_MAX, m_nLastBoneSetupFrame = 0.
    auto* base = reinterpret_cast<std::uint8_t*>(player.raw());
    *reinterpret_cast<std::uint32_t*>(base + kOffLastBoneSetupTime) = 0xFF7FFFFFu;
    *reinterpret_cast<std::int32_t*>(base + kOffLastBoneSetupFrame) = 0;
}

void set_abs_origin(const sdk::PlayerEntity& player, const core::Vec3& origin) noexcept {
    if (player.valid() && g_set_abs_origin) {
        g_set_abs_origin(player.raw(), origin);
    }
}

void set_abs_angles(const sdk::PlayerEntity& player, const core::Vec3& angles) noexcept {
    if (player.valid() && g_set_abs_angles) {
        g_set_abs_angles(player.raw(), angles);
    }
}

void update_anim_state(CSGOPlayerAnimState* state, float yaw, float pitch) noexcept {
    if (!state || g_animstate_update_addr == 0) {
        return;
    }
    // Verified against CS:GO 1.38.8.1 client.dll (0x103E7AAB..0x1043EE9C):
    // ecx = state, xmm1 = yaw, xmm2 = pitch, dummy 4-byte stack push (callee executes retn 4).
    const std::uintptr_t fn_addr = g_animstate_update_addr;
    CSGOPlayerAnimState* anim_ptr = state;
    const float y = yaw;
    const float p = pitch;
    const bool prev_allow = g_allow_internal_anim_update;
    g_allow_internal_anim_update = true;
    __asm {
        mov eax, fn_addr
        movss xmm1, y
        movss xmm2, p
        mov ecx, anim_ptr
        push 0
        call eax
    }
    g_allow_internal_anim_update = prev_allow;
}

float get_max_desync_delta(const CSGOPlayerAnimState* state) noexcept {
    if (!state) {
        return 0.0f;
    }
    // Reconstructs Anim_GetMaxDesyncDelta (0x4019CC20).
    const float walk_frac = std::clamp(state->speed_as_portion_of_walk_top_speed, 0.0f, 1.0f);
    float run_frac =
        ((0.80000001f - (state->stop_to_full_running_fraction * 0.30000001f)) - 1.0f) * walk_frac +
        1.0f;
    if (state->anim_duck_amount > 0.0f) {
        const float crouch_frac = std::clamp(state->speed_as_portion_of_crouch_top_speed, 0.0f, 1.0f);
        run_frac += (state->anim_duck_amount * crouch_frac) * (0.5f - run_frac);
    }
    return state->aim_yaw_max * run_frac;
}

void apply_resolver_pose_params(const CSGOPlayerAnimState* state, PoseParamArray& pose_params,
                                float yaw_delta, bool invert_body_lean) noexcept {
    if (!state) {
        return;
    }
    // Reconstructs Anim_ApplyResolverPoseParams (0x4047E9E0).
    const float max_delta = get_max_desync_delta(state);
    const float clamped_delta = std::clamp(yaw_delta, -max_delta, max_delta);
    const float foot_yaw = normalize_yaw(state->eye_yaw + clamped_delta);

    const std::int32_t idx_move_yaw = std::clamp(state->pose_move_yaw_idx, 0, 24);
    const std::int32_t idx_body_yaw = std::clamp(state->pose_body_yaw_idx, 0, 24);
    const std::int32_t idx_lean_yaw = std::clamp(state->pose_lean_yaw_idx, 0, 24);
    const std::int32_t idx_strafe_yaw = std::clamp(state->pose_strafe_yaw_idx, 0, 24);

    float vel_yaw = std::atan2(-state->velocity.y, -state->velocity.x) * kRadToDeg;
    if (vel_yaw < 0.0f) {
        vel_yaw += 360.0f;
    }
    const float move_yaw = normalize_yaw(angle_diff(vel_yaw, foot_yaw));

    float aim_delta = angle_diff(state->eye_yaw, foot_yaw);
    float body_yaw_deg = 0.0f;
    if (aim_delta >= 0.0f) {
        if (state->aim_yaw_max != 0.0f) {
            body_yaw_deg = (aim_delta / state->aim_yaw_max) * 60.0f;
        }
    } else if (state->aim_yaw_min != 0.0f) {
        body_yaw_deg = (aim_delta / state->aim_yaw_min) * -60.0f;
    }

    float strafe_yaw = move_yaw;
    if (invert_body_lean && state->ladder_weight > 0.0f) {
        strafe_yaw += 180.0f;
    }

    if (static_cast<std::size_t>(idx_move_yaw) < kMaxPoseParams) {
        pose_params[static_cast<std::size_t>(idx_move_yaw)] =
            remap_val_clamped(move_yaw, -180.0f, 180.0f, 0.0f, 1.0f);
    }
    if (static_cast<std::size_t>(idx_body_yaw) < kMaxPoseParams) {
        pose_params[static_cast<std::size_t>(idx_body_yaw)] =
            remap_val_clamped(body_yaw_deg, -60.0f, 60.0f, 0.0f, 1.0f);
    }
    if (static_cast<std::size_t>(idx_lean_yaw) < kMaxPoseParams) {
        const float ideal_diff = normalize_yaw(foot_yaw - state->move_yaw_ideal);
        pose_params[static_cast<std::size_t>(idx_lean_yaw)] =
            remap_val_clamped(ideal_diff, -180.0f, 180.0f, 0.0f, 1.0f);
    }
    if (static_cast<std::size_t>(idx_strafe_yaw) < kMaxPoseParams) {
        pose_params[static_cast<std::size_t>(idx_strafe_yaw)] =
            remap_val_clamped(normalize_yaw(strafe_yaw), -180.0f, 180.0f, 0.0f, 1.0f);
    }
}

bool build_bone_matrix(const sdk::PlayerEntity& player, const core::Vec3& origin,
                       const core::Vec3& abs_angles, const AnimLayerArray& layers,
                       const PoseParamArray& pose_params, std::int32_t bone_mask,
                       float cur_time, BoneMatrixArray& out_bones) noexcept {
    if (!player.valid() || !g_prediction) {
        return false;
    }

    // Reconstructs Anim_BuildBoneMatrix (0x40488590).
    auto* base = reinterpret_cast<std::uint8_t*>(player.raw());
    void* studio_hdr = get_studio_hdr(player);
    if (!studio_hdr) {
        return false;
    }

    const core::Vec3 saved_abs_origin = player.abs_origin();
    const core::Vec3 saved_abs_angles = get_abs_angles(player);

    std::int32_t layer_count = 0;
    AnimationLayer* live_layers = get_anim_overlays(player, &layer_count);
    AnimLayerArray saved_layers{};
    if (live_layers && layer_count > 0) {
        std::memcpy(saved_layers.data(), live_layers,
                    static_cast<std::size_t>(layer_count) * sizeof(AnimationLayer));
    }

    float* live_poses = get_pose_parameters(player);
    PoseParamArray saved_poses{};
    if (live_poses) {
        std::memcpy(saved_poses.data(), live_poses, sizeof(PoseParamArray));
    }

    const std::int32_t saved_effects = *reinterpret_cast<const std::int32_t*>(base + kOffEffects);
    auto* saved_bone_ptr = *reinterpret_cast<core::Matrix3x4* const*>(base + kOffBoneAccessorBones);

    sdk::GlobalVarsBase* globals = g_prediction->globals();
    const float saved_curtime = globals ? globals->cur_time : 0.0f;
    const float saved_frametime = globals ? globals->frame_time : 0.0f;

    if (globals) {
        globals->cur_time = cur_time;
        globals->frame_time = globals->interval_per_tick;
    }

    set_abs_origin(player, origin);
    set_abs_angles(player, {0.0f, abs_angles.y, 0.0f});

    if (live_layers && layer_count > 0) {
        std::memcpy(live_layers, layers.data(),
                    static_cast<std::size_t>(layer_count) * sizeof(AnimationLayer));
        if (layer_count > 12) {
            live_layers[12].weight = 0.0f;
            live_layers[12].cycle = 0.0f;
        }
    }
    if (live_poses) {
        std::memcpy(live_poses, pose_params.data(), sizeof(PoseParamArray));
    }

    *reinterpret_cast<std::int32_t*>(base + kOffEffects) = saved_effects | kEffectNoInterp;
    invalidate_bone_cache(player);

    const std::int32_t saved_occ_flags = *reinterpret_cast<const std::int32_t*>(base + kOffOcclusionFlags);
    const std::int32_t saved_occ_frame = *reinterpret_cast<const std::int32_t*>(base + kOffOcclusionFramecount);
    *reinterpret_cast<std::int32_t*>(base + kOffOcclusionFlags) = 4;
    *reinterpret_cast<std::int32_t*>(base + kOffOcclusionFramecount) = 0;
    *reinterpret_cast<std::int32_t*>(base + kOffBoneAccessorReadable) = 0;
    *reinterpret_cast<std::int32_t*>(base + kOffBoneAccessorWritable) = 0;

    // CS:GO C_BaseAnimating::SetupBones uses SSE movaps on m_BoneAccessor.m_pBones,
    // which requires strict 16-byte alignment, and copies m_CachedBoneData over `out` if non-null.
    alignas(16) BoneMatrixArray aligned_bones{};
    *reinterpret_cast<core::Matrix3x4**>(base + kOffBoneAccessorBones) = aligned_bones.data();

    const bool prev_allow = g_allow_internal_anim_update;
    g_allow_internal_anim_update = true;
    bool ok = false;
    void* renderable = base + 0x4;
    void** r_vt = *reinterpret_cast<void***>(renderable);
    if (r_vt && r_vt[13]) {
        using SetupBonesCallFn = bool(__thiscall*)(void*, core::Matrix3x4*, std::int32_t,
                                                   std::int32_t, float);
        ok = reinterpret_cast<SetupBonesCallFn>(r_vt[13])(renderable, nullptr, -1, bone_mask,
                                                          cur_time);
    }
    g_allow_internal_anim_update = prev_allow;
    if (ok) {
        out_bones = aligned_bones;
    }

    // Restore entity animation & bone state.
    *reinterpret_cast<std::int32_t*>(base + kOffOcclusionFlags) = saved_occ_flags;
    *reinterpret_cast<std::int32_t*>(base + kOffOcclusionFramecount) = saved_occ_frame;
    *reinterpret_cast<core::Matrix3x4**>(base + kOffBoneAccessorBones) = saved_bone_ptr;
    *reinterpret_cast<std::int32_t*>(base + kOffEffects) = saved_effects;
    if (live_layers && layer_count > 0) {
        std::memcpy(live_layers, saved_layers.data(),
                    static_cast<std::size_t>(layer_count) * sizeof(AnimationLayer));
    }
    if (live_poses) {
        std::memcpy(live_poses, saved_poses.data(), sizeof(PoseParamArray));
    }
    set_abs_origin(player, saved_abs_origin);
    set_abs_angles(player, saved_abs_angles);
    if (globals) {
        globals->cur_time = saved_curtime;
        globals->frame_time = saved_frametime;
    }

    return ok;
}

void apply_bone_cache(const sdk::PlayerEntity& player, const BoneMatrixArray& bones,
                      std::int32_t bone_count) noexcept {
    if (!player.valid()) {
        return;
    }
    auto* base = reinterpret_cast<std::uint8_t*>(player.raw());
    auto* cached = *reinterpret_cast<core::Matrix3x4**>(base + kOffCachedBoneData);
    const std::int32_t count = *reinterpret_cast<const std::int32_t*>(base + kOffCachedBoneCount);
    const std::int32_t copy_count = std::clamp(std::min(count, bone_count), 0, static_cast<std::int32_t>(kMaxBones));
    if (cached && copy_count > 0) {
        std::memcpy(cached, bones.data(), static_cast<std::size_t>(copy_count) * sizeof(core::Matrix3x4));
    }
    if (auto* accessor = *reinterpret_cast<core::Matrix3x4**>(base + kOffBoneAccessorBones);
        accessor && copy_count > 0) {
        std::memcpy(accessor, bones.data(), static_cast<std::size_t>(copy_count) * sizeof(core::Matrix3x4));
        if (g_attachment_helper) {
            if (void* hdr = get_studio_hdr(player)) {
                g_attachment_helper(player.raw(), hdr);
            }
        }
    }
}

void on_local_create_move_end(const sdk::PlayerEntity& local, const sdk::UserCmd* cmd,
                              bool send_packet, const core::Vec3& real_angles,
                              const core::Vec3& fake_angles,
                              const LocalPredState& pred) noexcept {
    if (!local.valid() || !cmd || !g_netvars || !g_prediction || !get_studio_hdr(local)) {
        return;
    }
    CSGOPlayerAnimState* state = get_anim_state(local);
    sdk::GlobalVarsBase* globals = g_prediction->globals();
    if (!state || !globals) {
        return;
    }

    auto* base = reinterpret_cast<std::uint8_t*>(local.raw());
    const float spawn_time = *reinterpret_cast<const float*>(base + g_spawn_time_offset);
    if (spawn_time != g_local_snapshot.spawn_time) {
        reset();
        g_local_snapshot.spawn_time = spawn_time;
    }

    std::int32_t layer_count = 0;
    AnimationLayer* live_layers = get_anim_overlays(local, &layer_count);
    float* live_poses = get_pose_parameters(local);
    if (!live_layers || !live_poses || layer_count <= 0) {
        return;
    }

    // Preserve server-replicated overlays (JUMP_OR_FALL, LAND, RECROUCH, WEAPON_ACTION)
    // and current entity fields before temporarily driving CCSGOPlayerAnimState with predicted data.
    AnimLayerArray networked_layers{};
    std::memcpy(networked_layers.data(), live_layers,
                static_cast<std::size_t>(layer_count) * sizeof(AnimationLayer));

    const std::int32_t flags_off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_fFlags"));
    const std::int32_t duck_off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_flDuckAmount"));
    const std::int32_t vel_off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_vecVelocity[0]"));

    const std::int32_t saved_flags =
        (flags_off > 0) ? *reinterpret_cast<const std::int32_t*>(base + flags_off) : pred.flags;
    const float saved_duck =
        (duck_off > 0) ? *reinterpret_cast<const float*>(base + duck_off) : pred.duck_amount;
    const core::Vec3 saved_vel =
        (vel_off > 0) ? *reinterpret_cast<const core::Vec3*>(base + vel_off) : pred.velocity;
    const core::Vec3 saved_abs_vel = *reinterpret_cast<const core::Vec3*>(base + 0x94);
    const core::Vec3 saved_abs_origin = local.abs_origin();
    const std::int32_t saved_move_state = local.move_state(*g_netvars);
    const bool saved_strafing = local.is_strafing(*g_netvars);
    const float saved_curtime = globals->cur_time;
    const float saved_frametime = globals->frame_time;

    if (!g_real_state_init) {
        std::memcpy(&g_real_anim_state, state, sizeof(CSGOPlayerAnimState));
        std::memcpy(g_real_layers.data(), networked_layers.data(),
                    static_cast<std::size_t>(layer_count) * sizeof(AnimationLayer));
        std::memcpy(g_real_poses.data(), live_poses, sizeof(PoseParamArray));
        g_real_state_init = true;
    }

    // Apply predicted movement state so CCSGOPlayerAnimState::Update matches server PlayerRunCommand.
    if (flags_off > 0) {
        *reinterpret_cast<std::int32_t*>(base + flags_off) = pred.flags;
    }
    if (duck_off > 0) {
        *reinterpret_cast<float*>(base + duck_off) = pred.duck_amount;
    }
    if (vel_off > 0) {
        *reinterpret_cast<core::Vec3*>(base + vel_off) = pred.velocity;
    }
    *reinterpret_cast<core::Vec3*>(base + 0x94) = pred.velocity;
    set_abs_origin(local, pred.origin);

    const std::uint32_t cmd_buttons = static_cast<std::uint32_t>(cmd->buttons);
    const std::int32_t cmd_move_state = compute_move_state(cmd_buttons);
    auto step_state = [&](CSGOPlayerAnimState& persistent_state, AnimLayerArray& persistent_layers,
                          PoseParamArray& persistent_poses, const core::Vec3& step_vel,
                          float step_dt) {
        const bool left_ground = (pred.flags & 1) == 0 && persistent_state.on_ground;
        std::memcpy(state, &persistent_state, sizeof(CSGOPlayerAnimState));
        merge_overlays(live_layers, persistent_layers.data(), networked_layers.data(), layer_count);
        if (layer_count > 4 && networked_layers[4].sequence > 0 &&
            (left_ground || live_layers[4].sequence <= 0)) {
            live_layers[4].sequence = networked_layers[4].sequence;
            live_layers[4].order = networked_layers[4].order;
            live_layers[4].owner = networked_layers[4].owner;
            if (left_ground) {
                live_layers[4].cycle = 0.0f;
            }
        }
        if (layer_count > 5 && live_layers[5].sequence <= 0 && networked_layers[5].sequence > 0) {
            live_layers[5].sequence = networked_layers[5].sequence;
            live_layers[5].order = networked_layers[5].order;
            live_layers[5].owner = networked_layers[5].owner;
        }
        std::memcpy(live_poses, persistent_poses.data(), sizeof(PoseParamArray));

        local.set_move_state(*g_netvars, cmd_move_state);
        local.set_strafing(*g_netvars, compute_strafing(state, cmd_buttons, step_vel));

        globals->cur_time = pred.sim_time;
        globals->frame_time = step_dt;
        state->last_update_frame = 0;
        state->last_update_time = pred.sim_time - step_dt;
        state->player = local.raw();

        update_anim_state(state, cmd->view_angles.y, cmd->view_angles.x);

        std::memcpy(&persistent_state, state, sizeof(CSGOPlayerAnimState));
        merge_overlays(persistent_layers.data(), live_layers, networked_layers.data(), layer_count);
        std::memcpy(persistent_poses.data(), live_poses, sizeof(PoseParamArray));
    };

    // 1. Step real server-equivalent animstate with the actual command view_angles
    // (choked desync yaw on !send_packet, real yaw on send_packet).
    step_state(g_real_anim_state, g_real_layers, g_real_poses, pred.velocity,
               globals->interval_per_tick);

    if (send_packet || !g_local_snapshot.valid) {
        g_local_snapshot.anim_state = g_real_anim_state;
        g_local_snapshot.layers = g_real_layers;
        g_local_snapshot.pose_params = g_real_poses;
        if (layer_count > 12) {
            g_local_snapshot.layers[12].weight = 0.0f;
            g_local_snapshot.layers[12].cycle = 0.0f;
        }
        g_local_snapshot.goal_feet_yaw = g_real_anim_state.goal_feet_yaw;
        g_local_snapshot.eye_yaw = g_real_anim_state.eye_yaw;
        g_local_snapshot.real_angles = real_angles;
        g_local_snapshot.sent_origin = pred.origin;

        BoneMatrixArray world_bones{};
        if (build_bone_matrix(local, pred.origin, {0.0f, g_local_snapshot.goal_feet_yaw, 0.0f},
                              g_local_snapshot.layers, g_local_snapshot.pose_params,
                              kBoneUsedByAnything, pred.sim_time, world_bones)) {
            shift_bones_by_origin(world_bones, {-pred.origin.x, -pred.origin.y, -pred.origin.z});
            g_local_snapshot.real_bones = world_bones;
            g_local_snapshot.valid = true;
            g_last_built_duck = pred.duck_amount;
            g_last_built_on_ground = (pred.flags & 1) != 0;
        }

        // 2. Step persistent fake/networked animstate (what un-resolved remote clients observe:
        // updated only on sent packets with unchoked eye_angles and networked origin delta).
        if (!g_fake_state_init) {
            g_fake_anim_state = g_real_anim_state;
            g_fake_layers = g_real_layers;
            g_fake_poses = g_real_poses;
            g_last_fake_sim_time = pred.sim_time;
            g_last_fake_origin = pred.origin;
            g_fake_state_init = true;
        }

        const float fake_dt =
            (pred.sim_time > g_last_fake_sim_time)
                ? std::clamp(pred.sim_time - g_last_fake_sim_time, globals->interval_per_tick, 0.3f)
                : globals->interval_per_tick;
        core::Vec3 net_vel{
            (pred.origin.x - g_last_fake_origin.x) / fake_dt,
            (pred.origin.y - g_last_fake_origin.y) / fake_dt,
            (pred.origin.z - g_last_fake_origin.z) / fake_dt,
        };
        if (net_vel.x * net_vel.x + net_vel.y * net_vel.y < 0.01f) {
            net_vel.x = 0.0f;
            net_vel.y = 0.0f;
        }
        if (vel_off > 0) {
            *reinterpret_cast<core::Vec3*>(base + vel_off) = net_vel;
        }
        *reinterpret_cast<core::Vec3*>(base + 0x94) = net_vel;

        step_state(g_fake_anim_state, g_fake_layers, g_fake_poses, net_vel, fake_dt);
        g_last_fake_sim_time = pred.sim_time;
        g_last_fake_origin = pred.origin;

        BoneMatrixArray fake_world{};
        if (build_bone_matrix(local, pred.origin, {0.0f, g_fake_anim_state.goal_feet_yaw, 0.0f},
                              g_fake_layers, g_fake_poses, kBoneUsedByAnything, pred.sim_time,
                              fake_world)) {
            shift_bones_by_origin(fake_world, {-pred.origin.x, -pred.origin.y, -pred.origin.z});
            g_local_snapshot.fake_bones = fake_world;
            g_local_snapshot.fake_angles = fake_angles;
            g_local_snapshot.fake_valid = true;
        }
    } else {
        // Anchor choked mid-air / crouch rebuilds to the sent-packet yaw/torso poses while
        // advancing predicted movement/jump/land/strafe layers from g_real_layers so +-120 deg
        // choked desync ticks cannot cause air jitter or leg twisting.
        const bool now_on_ground = (pred.flags & 1) != 0;
        const bool air_or_jump =
            !now_on_ground || !g_last_built_on_ground ||
            g_real_layers[4].weight > 0.001f || g_real_layers[5].weight > 0.001f;
        const bool duck_changing = std::fabs(pred.duck_amount - g_last_built_duck) > 0.01f;
        if (air_or_jump || duck_changing) {
            AnimLayerArray smooth_layers = g_local_snapshot.layers;
            PoseParamArray smooth_poses = g_local_snapshot.pose_params;
            merge_overlays(smooth_layers.data(), g_local_snapshot.layers.data(),
                           networked_layers.data(), layer_count);
            for (const std::size_t idx :
                 {std::size_t{4}, std::size_t{5}, std::size_t{6}, std::size_t{7}}) {
                if (idx < static_cast<std::size_t>(layer_count)) {
                    smooth_layers[idx] = g_real_layers[idx];
                }
            }
            if (layer_count > 12) {
                smooth_layers[12].weight = 0.0f;
                smooth_layers[12].cycle = 0.0f;
            }
            const std::size_t idx_jump_fall = static_cast<std::size_t>(std::clamp(
                g_local_snapshot.anim_state.pose_jump_fall_idx > 0
                    ? g_local_snapshot.anim_state.pose_jump_fall_idx
                    : 6,
                0, 23));
            smooth_poses[idx_jump_fall] = g_real_poses[idx_jump_fall];

            BoneMatrixArray world_bones{};
            if (build_bone_matrix(local, pred.origin,
                                  {0.0f, g_local_snapshot.goal_feet_yaw, 0.0f},
                                  smooth_layers, smooth_poses, kBoneUsedByAnything,
                                  pred.sim_time, world_bones)) {
                shift_bones_by_origin(world_bones, {-pred.origin.x, -pred.origin.y, -pred.origin.z});
                g_local_snapshot.real_bones = world_bones;
                g_last_built_duck = pred.duck_amount;
                g_last_built_on_ground = now_on_ground;
            }
        }
    }

    // Restore entity fields cleanly; keep server-driven overlays intact on live_layers.
    std::memcpy(state, &g_local_snapshot.anim_state, sizeof(CSGOPlayerAnimState));
    merge_overlays(live_layers, g_local_snapshot.layers.data(), networked_layers.data(),
                   layer_count);
    std::memcpy(live_poses, g_local_snapshot.pose_params.data(), sizeof(PoseParamArray));

    local.set_move_state(*g_netvars, saved_move_state);
    local.set_strafing(*g_netvars, saved_strafing);
    if (flags_off > 0) {
        *reinterpret_cast<std::int32_t*>(base + flags_off) = saved_flags;
    }
    if (duck_off > 0) {
        *reinterpret_cast<float*>(base + duck_off) = saved_duck;
    }
    if (vel_off > 0) {
        *reinterpret_cast<core::Vec3*>(base + vel_off) = saved_vel;
    }
    *reinterpret_cast<core::Vec3*>(base + 0x94) = saved_abs_vel;
    set_abs_origin(local, saved_abs_origin);
    globals->cur_time = saved_curtime;
    globals->frame_time = saved_frametime;
}

void on_frame_render_start(const sdk::PlayerEntity& local) noexcept {
    if (!local.valid() || !g_local_snapshot.valid || !g_netvars) {
        return;
    }
    // Keep local thirdperson render yaw synced without wiping server PostDataUpdate overlays.
    if (CSGOPlayerAnimState* state = get_anim_state(local)) {
        state->goal_feet_yaw = g_local_snapshot.goal_feet_yaw;
    }
    set_abs_angles(local, {0.0f, g_local_snapshot.goal_feet_yaw, 0.0f});
}

const LocalAnimSnapshot& get_local_snapshot() noexcept {
    return g_local_snapshot;
}

bool copy_local_real_bones_at_origin(const core::Vec3& origin,
                                     BoneMatrixArray& out_bones) noexcept {
    if (!g_local_snapshot.valid) {
        return false;
    }
    out_bones = g_local_snapshot.real_bones;
    shift_bones_by_origin(out_bones, origin);
    return true;
}

bool copy_local_fake_bones_at_origin(const core::Vec3& origin,
                                     BoneMatrixArray& out_bones) noexcept {
    if (!g_local_snapshot.fake_valid) {
        return false;
    }
    out_bones = g_local_snapshot.fake_bones;
    shift_bones_by_origin(out_bones, origin);
    return true;
}

} // namespace primordial::animation
