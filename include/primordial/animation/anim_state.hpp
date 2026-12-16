#pragma once

#include "primordial/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace primordial::animation {

inline constexpr std::size_t kMaxAnimLayers = 13;
inline constexpr std::size_t kMaxPoseParams = 24;
inline constexpr std::size_t kMaxBones = 256;
inline constexpr std::int32_t kBoneUsedByHitbox = 0x100;
inline constexpr std::int32_t kBoneUsedByAnything = 0x0007FF00;
inline constexpr std::int32_t kBoneUsedByServer = 0x300; // BONE_USED_BY_HITBOX | BONE_USED_BY_ATTACHMENT

// Verified against CS:GO 1.38.8.1 client.dll (0x1043E9E0) & primordial.bin (0x404874C0):
// stride 0x38 (56 bytes), 13 layers = 0x2D8 (728 bytes).
struct AnimationLayer {
    std::uint8_t pad_0x00[0x14]{};
    std::int32_t order{0};            // +0x14
    std::int32_t sequence{0};         // +0x18
    float prev_cycle{0.0f};           // +0x1C
    float weight{0.0f};               // +0x20
    float weight_delta_rate{0.0f};    // +0x24
    float playback_rate{0.0f};        // +0x28
    float cycle{0.0f};                // +0x2C
    void* owner{nullptr};             // +0x30
    std::int32_t bit_flags{0};        // +0x34
};
static_assert(sizeof(AnimationLayer) == 0x38, "AnimationLayer must be 0x38 bytes");

using AnimLayerArray = std::array<AnimationLayer, kMaxAnimLayers>;
using PoseParamArray = std::array<float, kMaxPoseParams>;
using BoneMatrixArray = std::array<core::Matrix3x4, kMaxBones>;

// Verified against CS:GO 1.38.8.1 client.dll (0x1043E9E0, 0x1043EEA0) & primordial.bin
// (0x40482FB0, 0x4019CC20, 0x4047E9E0): total size 0x348 (840 bytes).
struct CSGOPlayerAnimState {
    std::uint8_t pad_0x00[0x04]{};
    bool first_run_since_init{false};                    // +0x004
    std::uint8_t pad_0x05[0x5B]{};
    void* player{nullptr};                               // +0x060
    void* active_weapon{nullptr};                        // +0x064
    void* last_active_weapon{nullptr};                   // +0x068
    float last_update_time{0.0f};                        // +0x06C
    std::int32_t last_update_frame{0};                   // +0x070
    float last_update_increment{0.0f};                   // +0x074
    float eye_yaw{0.0f};                                 // +0x078
    float eye_pitch{0.0f};                               // +0x07C
    float goal_feet_yaw{0.0f};                           // +0x080
    float goal_feet_yaw_last{0.0f};                      // +0x084
    float move_yaw{0.0f};                                // +0x088
    float move_yaw_ideal{0.0f};                          // +0x08C
    float move_yaw_current_to_ideal{0.0f};               // +0x090
    std::uint8_t pad_0x94[0x04]{};
    float velocity_length_xy{0.0f};                      // +0x098
    float velocity_length_z{0.0f};                       // +0x09C
    std::uint8_t pad_0xA0[0x04]{};
    float anim_duck_amount{0.0f};                        // +0x0A4
    float duck_additional{0.0f};                         // +0x0A8
    std::uint8_t pad_0xAC[0x04]{};
    core::Vec3 position_current{};                       // +0x0B0
    core::Vec3 position_last{};                          // +0x0BC
    core::Vec3 velocity{};                               // +0x0C8
    std::uint8_t pad_0xD4[0x24]{};
    float speed_as_portion_of_walk_top_speed{0.0f};      // +0x0F8
    float speed_as_portion_of_crouch_top_speed{0.0f};    // +0x0FC
    std::uint8_t pad_0x100[0x08]{};
    bool on_ground{false};                               // +0x108
    bool landing{false};                                 // +0x109
    std::uint8_t pad_0x10A[0x12]{};
    float stop_to_full_running_fraction{0.0f};           // +0x11C
    std::uint8_t pad_0x120[0x54]{};
    std::uint8_t move_state_data[0x1C]{};                // +0x174
    float ladder_weight{0.0f};                           // +0x190
    std::uint8_t pad_0x194[0x04]{};
    float duration_in_air{0.0f};                         // +0x198
    std::uint8_t pad_0x19C[0x14]{};
    bool pose_lean_yaw_init{false};                      // +0x1B0
    std::uint8_t pad_0x1B1[0x03]{};
    std::int32_t pose_lean_yaw_idx{0};                   // +0x1B4
    std::uint8_t pad_0x1B8[0x2C]{};
    std::int32_t pose_move_yaw_idx{0};                   // +0x1E4
    std::uint8_t pad_0x1E8[0x14]{};
    std::int32_t pose_body_yaw_idx{0};                   // +0x1FC
    std::uint8_t pad_0x200[0x08]{};
    std::int32_t pose_body_pitch_idx{0};                 // +0x208
    std::uint8_t pad_0x20C[0x20]{};
    std::int32_t pose_jump_fall_idx{0};                  // +0x22C
    std::uint8_t pad_0x230[0x20]{};
    std::int32_t pose_strafe_yaw_idx{0};                 // +0x250
    std::uint8_t pad_0x254[0xD0]{};
    float smooth_height_val{0.0f};                       // +0x324
    bool smooth_height_valid{false};                     // +0x328
    std::uint8_t pad_0x329[0x07]{};
    float camera_smooth_height{0.0f};                    // +0x330
    float aim_yaw_min{-58.0f};                           // +0x334
    float aim_yaw_max{58.0f};                            // +0x338
    std::uint8_t pad_0x33C[0x0C]{};
};
static_assert(sizeof(CSGOPlayerAnimState) == 0x348, "CSGOPlayerAnimState must be 0x348 bytes");

// Verified offsets on C_CSPlayer in CS:GO 1.38.8.1 client.dll:
// - 0x1043E9E0: m_AnimOverlay.Base() = +0x2990, Count() = +0x299C
// - 0x101D3140: m_BoneAccessor.m_pBones = +0x26A8, m_ReadableBones = +0x26AC, m_WritableBones = +0x26B0
// - 0x101D3140: m_CachedBoneData.m_Memory.m_pMemory = +0x2914, m_Size = +0x2920, m_flLastBoneSetupTime = +0x2928
// - 0x103DE550: m_pAnimState = +0x9960, m_bUseNewAnimstate = +0x9B14
inline constexpr std::int32_t kOffLastBoneSetupFrame = 0x2690;
inline constexpr std::int32_t kOffPrevBoneMask = 0x269C;
inline constexpr std::int32_t kOffAccumulatedBoneMask = 0x26A0;
inline constexpr std::int32_t kOffBoneAccessorBones = 0x26A8;
inline constexpr std::int32_t kOffBoneAccessorReadable = 0x26AC;
inline constexpr std::int32_t kOffBoneAccessorWritable = 0x26B0;
inline constexpr std::int32_t kOffPoseParameters = 0x2778;
inline constexpr std::int32_t kOffCachedBoneData = 0x2914;
inline constexpr std::int32_t kOffCachedBoneCount = 0x2920;
inline constexpr std::int32_t kOffLastBoneSetupTime = 0x2928;
inline constexpr std::int32_t kOffAnimOverlayBase = 0x2990;
inline constexpr std::int32_t kOffAnimOverlayCount = 0x299C;
inline constexpr std::int32_t kOffAnimStatePtr = 0x9960;
inline constexpr std::int32_t kOffUseNewAnimState = 0x9B14;
// Verified in CS:GO 1.38.8.1 client.dll (0x103E81B0 + 0x101D3140):
// player + 0xA28 = m_nOcclusionMask, +0xA30 = m_iLastOcclusionCheckFrame,
// player + 0x28C0 (renderable + 2607*4) = m_iMostRecentModelBoneCounter.
inline constexpr std::int32_t kOffOcclusionFlags = 0xA28;
inline constexpr std::int32_t kOffOcclusionFramecount = 0xA30;
inline constexpr std::int32_t kOffMostRecentBoneCounter = 0x28C0;

// Verified C_CSPlayer::m_fEffects offset (0xF0 = 240 in 0x40488590 / 0x103DF170).
inline constexpr std::int32_t kOffEffects = 0x0F0;
inline constexpr std::int32_t kEffectNoInterp = 0x008;

} // namespace primordial::animation
