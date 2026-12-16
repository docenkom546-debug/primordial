#pragma once

#include "primordial/core/types.hpp"
#include "primordial/engine/netvars.hpp"

#include <cstdint>

namespace primordial::sdk {

class PlayerEntity {
public:
    explicit PlayerEntity(void* raw) noexcept : raw_(raw) {}

    [[nodiscard]] bool valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] void* raw() const noexcept { return raw_; }

    [[nodiscard]] std::int32_t entindex() const noexcept {
        if (!raw_) {
            return -1;
        }
        void* networkable = reinterpret_cast<std::uint8_t*>(raw_) + 0x8;
        void** vtable = *reinterpret_cast<void***>(networkable);
        if (!vtable || !vtable[10]) {
            return -1;
        }
        using Fn = std::int32_t(__thiscall*)(void*);
        return reinterpret_cast<Fn>(vtable[10])(networkable);
    }
    [[nodiscard]] bool dormant() const noexcept {
        return raw_ != nullptr && *reinterpret_cast<const bool*>(
                                      reinterpret_cast<const std::uint8_t*>(raw_) + 0xED);
    }

    [[nodiscard]] std::int32_t health(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(
            netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_iHealth")));
    }

    [[nodiscard]] std::int32_t team(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(
            netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_iTeamNum")));
    }

    [[nodiscard]] std::int32_t flags(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(
            netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"), engine::fnv1a_str("m_fFlags")));
    }

    [[nodiscard]] core::Vec3 origin(const engine::NetvarManager& netvars) const noexcept {
        return read<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                                   engine::fnv1a_str("m_vecOrigin")));
    }

    // Verified against CS:GO 1.38.8.1 client.dll C_CSPlayer::GetAbsOrigin (vtable[10], 0x1E7330).
    [[nodiscard]] core::Vec3 abs_origin() const noexcept {
        if (!raw_) {
            return {};
        }
        void** vtable = *reinterpret_cast<void***>(raw_);
        if (!vtable || !vtable[10]) {
            return {};
        }
        using Fn = const core::Vec3&(__thiscall*)(void*);
        return reinterpret_cast<Fn>(vtable[10])(raw_);
    }

    // Verified against CS:GO 1.38.8.1 client.dll C_BaseAnimating::SetupBones (0x101D3DF8):
    // SetupBones uses edi = IClientRenderable* (this + 4), accessing [edi+0x2910] and [edi+0x291C],
    // so relative to C_CSPlayer* (this): m_pMemory = +0x2914, m_Size = +0x2920.
    [[nodiscard]] bool cached_bone_data(const core::Matrix3x4*& out_bones,
                                        std::int32_t& out_count) const noexcept {
        out_bones = nullptr;
        out_count = 0;
        if (!raw_) {
            return false;
        }
        const auto* base = reinterpret_cast<const std::uint8_t*>(raw_);
        const auto* bones = *reinterpret_cast<const core::Matrix3x4* const*>(base + 0x2914);
        const std::int32_t count = *reinterpret_cast<const std::int32_t*>(base + 0x2920);
        if (!bones || count <= 0 || count > 256) {
            return false;
        }
        out_bones = bones;
        out_count = count;
        return true;
    }

    [[nodiscard]] core::Vec3 velocity(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_vecVelocity[0]"));
        if (off <= 0) {
            off = 0x114;
        }
        return read<core::Vec3>(off);
    }

    [[nodiscard]] std::int32_t observer_mode(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                     engine::fnv1a_str("m_iObserverMode")));
    }

    [[nodiscard]] std::uint32_t observer_target_handle(
        const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint32_t>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                      engine::fnv1a_str("m_hObserverTarget")));
    }

    [[nodiscard]] std::uint8_t life_state(const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint8_t>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                     engine::fnv1a_str("m_lifeState")));
    }

    [[nodiscard]] std::int32_t armor(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                     engine::fnv1a_str("m_ArmorValue")));
    }

    [[nodiscard]] bool has_helmet(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                             engine::fnv1a_str("m_bHasHelmet")));
    }

    [[nodiscard]] bool has_defuser(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                             engine::fnv1a_str("m_bHasDefuser")));
    }

    [[nodiscard]] bool is_scoped(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                             engine::fnv1a_str("m_bIsScoped")));
    }

    void set_scoped(const engine::NetvarManager& netvars, bool value) const noexcept {
        write<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                       engine::fnv1a_str("m_bIsScoped")),
                    value);
    }

    [[nodiscard]] bool is_defusing(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                             engine::fnv1a_str("m_bIsDefusing")));
    }

    [[nodiscard]] float flash_duration(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                              engine::fnv1a_str("m_flFlashDuration")));
    }

    [[nodiscard]] std::uint32_t ragdoll_player_handle(
        const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint32_t>(netvars.get_offset(engine::fnv1a_str("DT_CSRagdoll"),
                                                      engine::fnv1a_str("m_hPlayer")));
    }

    [[nodiscard]] std::int32_t account(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                     engine::fnv1a_str("m_iAccount")));
    }

    [[nodiscard]] float duck_amount(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_flDuckAmount")));
    }

    [[nodiscard]] float duck_speed(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_flDuckSpeed")));
    }

    // Verified in CS:GO 1.38.8.1 client.dll datamap m_MoveType (0x10dac454)
    [[nodiscard]] std::uint8_t move_type() const noexcept { return read<std::uint8_t>(0x25C); }

    // Verified in CS:GO 1.38.8.1 client.dll datamap m_surfaceFriction (0x10dae734)
    [[nodiscard]] float surface_friction() const noexcept { return read<float>(0x323C); }

    [[nodiscard]] core::Vec3 ladder_normal(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_vecLadderNormal"));
        if (off <= 0) {
            off = 0x3240;
        }
        return read<core::Vec3>(off);
    }

    [[nodiscard]] std::int32_t tick_base(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_nTickBase"));
        if (off <= 0) {
            off = 0x3440;
        }
        return read<std::int32_t>(off);
    }

    void set_tick_base(const engine::NetvarManager& netvars, std::int32_t value) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_nTickBase"));
        if (off <= 0) {
            off = 0x3440;
        }
        write<std::int32_t>(off, value);
    }

    [[nodiscard]] float simulation_time(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                              engine::fnv1a_str("m_flSimulationTime"));
        if (off <= 0) {
            off = 0x268;
        }
        return read<float>(off);
    }

    [[nodiscard]] std::int32_t move_state(const engine::NetvarManager& netvars) const noexcept {
        const std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                    engine::fnv1a_str("m_iMoveState"));
        return off > 0 ? read<std::int32_t>(off) : 0;
    }

    void set_move_state(const engine::NetvarManager& netvars, std::int32_t value) const noexcept {
        const std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                    engine::fnv1a_str("m_iMoveState"));
        if (off > 0) {
            write<std::int32_t>(off, value);
        }
    }

    [[nodiscard]] bool is_strafing(const engine::NetvarManager& netvars) const noexcept {
        const std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                    engine::fnv1a_str("m_bStrafing"));
        return off > 0 ? read<bool>(off) : false;
    }

    void set_strafing(const engine::NetvarManager& netvars, bool value) const noexcept {
        const std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                    engine::fnv1a_str("m_bStrafing"));
        if (off > 0) {
            write<bool>(off, value);
        }
    }

    [[nodiscard]] float max_speed(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                              engine::fnv1a_str("m_flMaxspeed"));
        if (off <= 0) {
            off = 0x3258;
        }
        return read<float>(off);
    }

    // Verified in CS:GO 1.38.8.1 & Skeet normalized_air_final.cpp:41 (vtable[0x450 / 4] = 276).
    [[nodiscard]] float get_player_max_speed() const noexcept {
        if (!raw_) {
            return 250.0f;
        }
        void** vtable = *reinterpret_cast<void***>(raw_);
        if (!vtable || !vtable[276]) {
            return 250.0f;
        }
        using Fn = float(__thiscall*)(void*);
        const float spd = reinterpret_cast<Fn>(vtable[276])(raw_);
        return (spd > 1.0f && spd < 1000.0f) ? spd : 250.0f;
    }

    [[nodiscard]] std::uint32_t ground_entity_handle(
        const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint32_t>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                      engine::fnv1a_str("m_hGroundEntity")));
    }

    [[nodiscard]] float velocity_modifier(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                              engine::fnv1a_str("m_flVelocityModifier")));
    }

    [[nodiscard]] std::uint8_t water_level() const noexcept { return read<std::uint8_t>(0x25E); }

    [[nodiscard]] core::Vec3 view_offset(const engine::NetvarManager& netvars) const noexcept {
        return read<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                   engine::fnv1a_str("m_vecViewOffset[0]")));
    }

    [[nodiscard]] std::uint32_t active_weapon_handle(
        const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint32_t>(netvars.get_offset(
            engine::fnv1a_str("DT_BaseCombatCharacter"), engine::fnv1a_str("m_hActiveWeapon")));
    }

    [[nodiscard]] float next_attack(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BaseCombatCharacter"),
                                              engine::fnv1a_str("m_flNextAttack")));
    }

    [[nodiscard]] core::Vec3 mins(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                              engine::fnv1a_str("m_vecMins"));
        if (off <= 0) {
            const std::int32_t col = netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                                        engine::fnv1a_str("m_Collision"));
            const std::int32_t sub = netvars.get_offset(engine::fnv1a_str("DT_CollisionProperty"),
                                                        engine::fnv1a_str("m_vecMins"));
            if (col > 0 && sub >= 0) {
                off = col + sub;
            }
        }
        return (off > 0) ? read<core::Vec3>(off) : core::Vec3{-16.0f, -16.0f, 0.0f};
    }

    [[nodiscard]] core::Vec3 maxs(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                              engine::fnv1a_str("m_vecMaxs"));
        if (off <= 0) {
            const std::int32_t col = netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                                        engine::fnv1a_str("m_Collision"));
            const std::int32_t sub = netvars.get_offset(engine::fnv1a_str("DT_CollisionProperty"),
                                                        engine::fnv1a_str("m_vecMaxs"));
            if (col > 0 && sub >= 0) {
                off = col + sub;
            }
        }
        return (off > 0) ? read<core::Vec3>(off) : core::Vec3{16.0f, 16.0f, 72.0f};
    }

    void set_spotted(const engine::NetvarManager& netvars, bool value) const noexcept {
        write<bool>(netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                       engine::fnv1a_str("m_bSpotted")),
                    value);
    }

    void set_flash_max_alpha(const engine::NetvarManager& netvars, float value) const noexcept {
        write<float>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                        engine::fnv1a_str("m_flFlashMaxAlpha")),
                     value);
    }

    [[nodiscard]] core::Vec3 eye_angles(const engine::NetvarManager& netvars) const noexcept {
        return read<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                                   engine::fnv1a_str("m_angEyeAngles[0]")));
    }

    // Verified in CS:GO 1.38.8.1 client.dll CPrediction::RunCommand (0x10343BF0, +1492 = vtable[373]).
    void set_local_view_angles(const core::Vec3& angles) const noexcept {
        if (!raw_) {
            return;
        }
        void** vtable = *reinterpret_cast<void***>(raw_);
        if (!vtable || !vtable[373]) {
            return;
        }
        using Fn = void(__thiscall*)(void*, const core::Vec3&);
        reinterpret_cast<Fn>(vtable[373])(raw_, angles);
    }

    [[nodiscard]] core::Vec3 aim_punch(const engine::NetvarManager& netvars) const noexcept {
        return read<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                   engine::fnv1a_str("m_aimPunchAngle")));
    }

    [[nodiscard]] core::Vec3 view_punch(const engine::NetvarManager& netvars) const noexcept {
        return read<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                                   engine::fnv1a_str("m_viewPunchAngle")));
    }

    void set_aim_punch(const engine::NetvarManager& netvars, const core::Vec3& v) const noexcept {
        write<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                             engine::fnv1a_str("m_aimPunchAngle")),
                          v);
    }

    void set_view_punch(const engine::NetvarManager& netvars, const core::Vec3& v) const noexcept {
        write<core::Vec3>(netvars.get_offset(engine::fnv1a_str("DT_BasePlayer"),
                                             engine::fnv1a_str("m_viewPunchAngle")),
                          v);
    }

    [[nodiscard]] bool in_buy_zone(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_CSPlayer"),
                                             engine::fnv1a_str("m_bInBuyZone")));
    }

    [[nodiscard]] std::uint32_t owner_entity_handle(
        const engine::NetvarManager& netvars) const noexcept {
        return read<std::uint32_t>(netvars.get_offset(engine::fnv1a_str("DT_BaseEntity"),
                                                      engine::fnv1a_str("m_hOwnerEntity")));
    }

    [[nodiscard]] float c4_blow_time(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_PlantedC4"),
                                              engine::fnv1a_str("m_flC4Blow")));
    }

    [[nodiscard]] bool c4_defused(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_PlantedC4"),
                                             engine::fnv1a_str("m_bBombDefused")));
    }

    [[nodiscard]] const engine::ClientClass* client_class() const noexcept {
        if (!raw_) {
            return nullptr;
        }
        void* networkable = reinterpret_cast<std::uint8_t*>(raw_) + 0x8;
        void** vtable = *reinterpret_cast<void***>(networkable);
        if (!vtable || !vtable[2]) {
            return nullptr;
        }
        using Fn = const engine::ClientClass*(__thiscall*)(void*);
        return reinterpret_cast<Fn>(vtable[2])(networkable);
    }

    [[nodiscard]] const void* get_model() const noexcept {
        if (!raw_) {
            return nullptr;
        }
        void* renderable = reinterpret_cast<std::uint8_t*>(raw_) + 0x4;
        void** vtable = *reinterpret_cast<void***>(renderable);
        if (!vtable || !vtable[8]) {
            return nullptr;
        }
        using Fn = const void*(__thiscall*)(void*);
        return reinterpret_cast<Fn>(vtable[8])(renderable);
    }

    [[nodiscard]] bool setup_bones(core::Matrix3x4* out, std::int32_t max_bones,
                                   std::int32_t mask, float cur_time) const noexcept {
        if (!raw_ || !out || max_bones <= 0) {
            return false;
        }
        void* renderable = reinterpret_cast<std::uint8_t*>(raw_) + 0x4;
        void** vtable = *reinterpret_cast<void***>(renderable);
        if (!vtable || !vtable[13]) {
            return false;
        }
        using Fn = bool(__thiscall*)(void*, core::Matrix3x4*, std::int32_t, std::int32_t, float);
        return reinterpret_cast<Fn>(vtable[13])(renderable, out, max_bones, mask, cur_time);
    }

private:
    template <typename T>
    [[nodiscard]] T read(std::int32_t offset) const noexcept {
        if (!raw_ || offset <= 0) {
            return T{};
        }
        return *reinterpret_cast<const T*>(reinterpret_cast<const std::uint8_t*>(raw_) + offset);
    }

    template <typename T>
    void write(std::int32_t offset, const T& value) const noexcept {
        if (!raw_ || offset <= 0) {
            return;
        }
        *reinterpret_cast<T*>(reinterpret_cast<std::uint8_t*>(raw_) + offset) = value;
    }

    void* raw_{nullptr};
};

class WeaponEntity {
public:
    explicit WeaponEntity(void* raw) noexcept : raw_(raw) {}

    [[nodiscard]] bool valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] void* raw() const noexcept { return raw_; }

    [[nodiscard]] std::int32_t entindex() const noexcept {
        if (!raw_) {
            return -1;
        }
        void* networkable = reinterpret_cast<std::uint8_t*>(raw_) + 0x8;
        void** vtable = *reinterpret_cast<void***>(networkable);
        if (!vtable || !vtable[10]) {
            return -1;
        }
        using Fn = std::int32_t(__thiscall*)(void*);
        return reinterpret_cast<Fn>(vtable[10])(networkable);
    }

    [[nodiscard]] std::int32_t weapon_mode(const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_WeaponCSBase"),
                                              engine::fnv1a_str("m_weaponMode"));
        if (off <= 0) {
            off = netvars.get_offset(engine::fnv1a_str("DT_WeaponCSBaseGun"),
                                     engine::fnv1a_str("m_weaponMode"));
        }
        return (off > 0) ? read<std::int32_t>(off) : 0;
    }

    [[nodiscard]] std::int32_t zoom_level(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(engine::fnv1a_str("DT_WeaponCSBaseGun"),
                                                     engine::fnv1a_str("m_zoomLevel")));
    }

    [[nodiscard]] float next_primary_attack(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BaseCombatWeapon"),
                                              engine::fnv1a_str("m_flNextPrimaryAttack")));
    }

    [[nodiscard]] float next_secondary_attack(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BaseCombatWeapon"),
                                              engine::fnv1a_str("m_flNextSecondaryAttack")));
    }

    [[nodiscard]] bool pin_pulled(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_BaseCSGrenade"),
                                             engine::fnv1a_str("m_bPinPulled")));
    }

    [[nodiscard]] float throw_time(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BaseCSGrenade"),
                                              engine::fnv1a_str("m_fThrowTime")));
    }

    [[nodiscard]] float throw_strength(const engine::NetvarManager& netvars) const noexcept {
        return read<float>(netvars.get_offset(engine::fnv1a_str("DT_BaseCSGrenade"),
                                              engine::fnv1a_str("m_flThrowStrength")));
    }

    [[nodiscard]] bool is_held_by_player(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_BaseCSGrenade"),
                                             engine::fnv1a_str("m_bIsHeldByPlayer")));
    }

    [[nodiscard]] bool redraw(const engine::NetvarManager& netvars) const noexcept {
        return read<bool>(netvars.get_offset(engine::fnv1a_str("DT_BaseCSGrenade"),
                                             engine::fnv1a_str("m_bRedraw")));
    }

    // Verified in CS:GO 1.38.8.1 client.dll (0x1069B4E0 +0x710 = vtable[452]) & Skeet grenade_command.cpp:59.
    [[nodiscard]] float throw_velocity() const noexcept {
        if (!raw_) {
            return 750.0f;
        }
        void** vtable = *reinterpret_cast<void***>(raw_);
        if (!vtable || !vtable[452]) {
            return 750.0f;
        }
        using Fn = float(__thiscall*)(void*);
        const float vel = reinterpret_cast<Fn>(vtable[452])(raw_);
        return (vel > 10.0f && vel < 5000.0f) ? vel : 750.0f;
    }

    [[nodiscard]] std::int16_t item_definition_index(
        const engine::NetvarManager& netvars) const noexcept {
        std::int32_t off = netvars.get_offset(engine::fnv1a_str("DT_BaseAttributableItem"),
                                              engine::fnv1a_str("m_iItemDefinitionIndex"));
        if (off <= 0) {
            off = netvars.get_offset(engine::fnv1a_str("DT_ScriptCreatedItem"),
                                     engine::fnv1a_str("m_iItemDefinitionIndex"));
        }
        return read<std::int16_t>(off);
    }

    [[nodiscard]] std::int32_t clip1(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(engine::fnv1a_str("DT_BaseCombatWeapon"),
                                                     engine::fnv1a_str("m_iClip1")));
    }

    [[nodiscard]] std::int32_t reserve_ammo(const engine::NetvarManager& netvars) const noexcept {
        return read<std::int32_t>(netvars.get_offset(
            engine::fnv1a_str("DT_BaseCombatWeapon"),
            engine::fnv1a_str("m_iPrimaryReserveAmmoCount")));
    }

private:
    template <typename T>
    [[nodiscard]] T read(std::int32_t offset) const noexcept {
        if (!raw_ || offset <= 0) {
            return T{};
        }
        return *reinterpret_cast<const T*>(reinterpret_cast<const std::uint8_t*>(raw_) + offset);
    }

    void* raw_{nullptr};
};

} // namespace primordial::sdk
