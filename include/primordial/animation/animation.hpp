#pragma once

#include "primordial/animation/anim_state.hpp"
#include "primordial/core/types.hpp"
#include "primordial/engine/hooks.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/sdk_types.hpp"

#include <cstdint>

namespace primordial::engine {
class EngineClient;
}

namespace primordial::animation {

struct LocalPredState {
    core::Vec3 origin{};
    core::Vec3 velocity{};
    std::int32_t flags{0};
    float duck_amount{0.0f};
    float sim_time{0.0f};
};

struct LocalAnimSnapshot {
    bool valid{false};
    bool fake_valid{false};
    float goal_feet_yaw{0.0f};
    float eye_yaw{0.0f};
    float spawn_time{0.0f};
    core::Vec3 real_angles{};
    core::Vec3 fake_angles{};
    core::Vec3 shoot_origin{};
    core::Vec3 sent_origin{};
    CSGOPlayerAnimState anim_state{};
    AnimLayerArray layers{};
    PoseParamArray pose_params{};
    // Origin-relative cached bone matrices (matching 0x404874C0).
    BoneMatrixArray real_bones{};
    BoneMatrixArray fake_bones{};
};

bool initialize(engine::HookManager& hooks, const engine::EngineClient& eng,
                const engine::NetvarManager& netvars,
                const engine::EnginePrediction& pred) noexcept;
void shutdown() noexcept;
void reset() noexcept;

// Called at the end of IClientMode::CreateMove (0x40482FB0 + 0x40485BE0).
void on_local_create_move_end(const sdk::PlayerEntity& local, const sdk::UserCmd* cmd,
                              bool send_packet, const core::Vec3& real_angles,
                              const core::Vec3& fake_angles,
                              const LocalPredState& pred) noexcept;

// Called from FrameStageNotify(FRAME_RENDER_START) to sync local render angles (0x40485790).
void on_frame_render_start(const sdk::PlayerEntity& local) noexcept;

using EnemyBonesQueryFn = bool (*)(std::int32_t entindex, const core::Vec3& abs_origin,
                                   std::int32_t bone_mask,
                                   BoneMatrixArray& out_bones) noexcept;
void set_enemy_bones_query(EnemyBonesQueryFn fn) noexcept;

// Controls whether internal SetupBones / UpdateClientSideAnimation calls pass straight through.
void set_allow_internal_anim_update(bool allow) noexcept;
[[nodiscard]] bool is_internal_anim_update_allowed() noexcept;

// Helpers matching primordial.bin animation primitives.
[[nodiscard]] CSGOPlayerAnimState* get_anim_state(const sdk::PlayerEntity& player) noexcept;
[[nodiscard]] AnimationLayer* get_anim_overlays(const sdk::PlayerEntity& player,
                                                std::int32_t* out_count = nullptr) noexcept;
[[nodiscard]] float* get_pose_parameters(const sdk::PlayerEntity& player) noexcept;

void invalidate_bone_cache(const sdk::PlayerEntity& player) noexcept;
void set_abs_origin(const sdk::PlayerEntity& player, const core::Vec3& origin) noexcept;
void set_abs_angles(const sdk::PlayerEntity& player, const core::Vec3& angles) noexcept;
void update_anim_state(CSGOPlayerAnimState* state, float yaw, float pitch) noexcept;

// Reconstructs Anim_GetMaxDesyncDelta (0x4019CC20).
[[nodiscard]] float get_max_desync_delta(const CSGOPlayerAnimState* state) noexcept;

// Reconstructs Anim_ApplyResolverPoseParams (0x4047E9E0).
void apply_resolver_pose_params(const CSGOPlayerAnimState* state, PoseParamArray& pose_params,
                                float yaw_delta, bool invert_body_lean) noexcept;

// Reconstructs Anim_BuildBoneMatrix (0x40488590): builds bone matrix for arbitrary pose/layers.
bool build_bone_matrix(const sdk::PlayerEntity& player, const core::Vec3& origin,
                       const core::Vec3& abs_angles, const AnimLayerArray& layers,
                       const PoseParamArray& pose_params, std::int32_t bone_mask,
                       float cur_time, BoneMatrixArray& out_bones) noexcept;

// Writes cached bone matrix into player's m_CachedBoneData (0x40478030).
void apply_bone_cache(const sdk::PlayerEntity& player, const BoneMatrixArray& bones,
                      std::int32_t bone_count = 128) noexcept;

[[nodiscard]] const LocalAnimSnapshot& get_local_snapshot() noexcept;
[[nodiscard]] bool copy_local_real_bones_at_origin(const core::Vec3& origin,
                                                   BoneMatrixArray& out_bones) noexcept;
[[nodiscard]] bool copy_local_fake_bones_at_origin(const core::Vec3& origin,
                                                   BoneMatrixArray& out_bones) noexcept;

} // namespace primordial::animation
