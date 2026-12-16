#pragma once

#include "primordial/animation/anim_state.hpp"
#include "primordial/core/types.hpp"
#include "primordial/engine/cvar.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/trace.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace primordial::lagcomp {

inline constexpr std::size_t kMaxLagRecords = 32;
inline constexpr std::size_t kMaxResolverPoses = 9;

enum class ResolverBranch : std::int32_t {
    center = 0,
    right_full = 1,
    right_half = 2,
    left_full = 3,
    left_half = 4,
    base_copy = 5,
    roll_delta = 6,
    roll_neg50 = 7,
    roll_pos50 = 8,
};

struct ResolverPoseMatrix {
    animation::PoseParamArray pose_params{};
    float goal_feet_yaw{0.0f};
    float resolver_delta{0.0f};
    animation::BoneMatrixArray bones{};
    bool valid{false};
};

// Reconstructs the per-tick LagRecord struct (0x401980F0, 0x40199A30, 0x40199410).
struct LagRecord {
    std::int32_t player_index{0};
    std::int32_t record_index{0};
    sdk::PlayerEntity player{nullptr};

    core::Vec3 origin{};
    core::Vec3 abs_origin{};
    core::Vec3 velocity{};
    core::Vec3 corrected_velocity{};
    core::Vec3 eye_angles{};
    core::Vec3 clamped_eye_angles{};
    core::Vec3 view_angles_to_local{};
    core::Vec3 mins{};
    core::Vec3 maxs{};

    std::int32_t flags{0};
    std::int32_t eflags{0};
    std::int32_t effects{0};
    float duck_amount{0.0f};
    float duck_speed{0.0f};
    float lower_body_yaw{0.0f};
    float thirdperson_recoil{0.0f};
    float max_speed{250.0f};

    animation::AnimLayerArray layers{};
    animation::PoseParamArray pose_params{};
    animation::CSGOPlayerAnimState anim_state{};
    bool has_anim_state{false};

    float sim_time{0.0f};
    float old_sim_time{0.0f};
    float cur_time{0.0f};
    std::int32_t choked_ticks{1};
    bool dormant{false};
    bool prev_dormant{false};
    bool shot{false};
    bool broke_lc{false};
    bool extrapolated{false};
    float last_shot_time{0.0f};
    void* weapon{nullptr};

    animation::BoneMatrixArray base_bones{};
    bool base_bones_valid{false};

    std::array<ResolverPoseMatrix, kMaxResolverPoses> resolver_poses{};
    bool resolver_poses_valid{false};

    animation::BoneMatrixArray resolved_bones{};
    bool resolved_bones_valid{false};

    animation::BoneMatrixArray body_lean_bones{};
    bool body_lean_bones_valid{false};

    std::int32_t resolver_mode{0};
    float resolved_yaw{0.0f};
    float resolver_delta{0.0f};
    bool is_jittering{false};
    bool has_body_lean{false};
};

// Reconstructs PlayerEntry per entity slot 1..64 (0x401A0EA0, 0x401A0110).
struct PlayerEntry {
    std::int32_t index{0};
    sdk::PlayerEntity player{nullptr};
    std::deque<LagRecord> records{};

    animation::BoneMatrixArray dormant_bones{};
    bool has_dormant_bones{false};
    animation::BoneMatrixArray live_bones{};
    bool has_live_bones{false};

    core::Vec3 last_origin{};
    core::Vec3 last_dormant_origin{};
    float last_update_time{0.0f};
    float last_active_time{0.0f};
    float spawn_time{0.0f};
    bool has_dormant_data{false};
    bool valid_for_aimbot{false};

    // Resolver state counters (0x401D7430, 0x401898E0).
    std::int32_t misses{0};
    std::int32_t body_lean_misses{0};
    std::int32_t override_mode{0};
    float last_resolved_yaw{0.0f};
};

struct PlayerBackup {
    sdk::PlayerEntity player{nullptr};
    core::Vec3 origin{};
    core::Vec3 abs_origin{};
    core::Vec3 mins{};
    core::Vec3 maxs{};
    animation::BoneMatrixArray cached_bones{};
    std::int32_t bone_count{0};
    bool valid{false};
};

void initialize(const engine::EngineClient& eng, const engine::NetvarManager& netvars,
                const engine::CvarManager& cvars, const engine::EnginePrediction& pred,
                const engine::EngineTrace& trace) noexcept;
void shutdown() noexcept;
void reset() noexcept;

// Called in FrameStageNotify(FRAME_NET_UPDATE_END) to capture records & animate enemies (0x401A4C10 + 0x40486890).
void on_net_update_end(const sdk::PlayerEntity& local) noexcept;

// Returns valid entry for player index 1..64 (0x401A0F10).
[[nodiscard]] PlayerEntry* get_entry(std::int32_t player_index) noexcept;
[[nodiscard]] const PlayerEntry* get_entry_const(std::int32_t player_index) noexcept;

// Returns true if record falls within CS:GO lag compensation window (sv_maxunlag + latency).
[[nodiscard]] bool is_record_valid(const LagRecord& record) noexcept;

// Computes target tick_count for UserCmd given a LagRecord (sim_time + lerp).
[[nodiscard]] std::int32_t get_record_tick_count(const LagRecord& record) noexcept;

// Returns interpolated lerp time in seconds (cl_interp / cl_interp_ratio / cl_updaterate).
[[nodiscard]] float get_lerp_time() noexcept;
[[nodiscard]] float get_fake_ping_seconds() noexcept;

// Returns chronological valid records (newest first) for aimbot scanning.
void collect_valid_records(std::int32_t player_index,
                         std::vector<LagRecord*>& out_records) noexcept;

// Extrapolates a player record forward by ticks when breaking lagcomp (0x401A0FE0, 0x4019B1A0).
bool extrapolate_record(const PlayerEntry& entry, const LagRecord& base_record,
                        std::int32_t ticks, LagRecord& out_record) noexcept;

// Backup, apply, and restore player hitbox/bone/origin state for tracing (0x4019D660 / 0x4019AF70).
void backup_player(const sdk::PlayerEntity& player, PlayerBackup& out_backup) noexcept;
void apply_record(const LagRecord& record, bool expand_bounds = false) noexcept;
void restore_player(const PlayerBackup& backup) noexcept;

} // namespace primordial::lagcomp
