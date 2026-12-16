#include "primordial/lagcomp/lagcomp.hpp"

#include "primordial/animation/animation.hpp"
#include "primordial/engine/exploits.hpp"
#include "primordial/resolver/resolver.hpp"
#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/visuals/visuals.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace primordial::lagcomp {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kBreakLcDistSqr = 4096.0f;

const engine::EngineClient* g_engine = nullptr;
const engine::NetvarManager* g_netvars = nullptr;
const engine::CvarManager* g_cvars = nullptr;
const engine::EnginePrediction* g_prediction = nullptr;
const engine::EngineTrace* g_trace = nullptr;

std::array<PlayerEntry, 65> g_entries{};

bool g_override_active = false;
std::int32_t g_override_player_idx = 0;
core::Vec3 g_override_origin{};
animation::BoneMatrixArray g_override_bones{};

[[nodiscard]] bool is_valid_bone_matrix(const core::Matrix3x4& mat) noexcept {
    return mat.m[0][0] != 0.0f || mat.m[0][1] != 0.0f || mat.m[0][2] != 0.0f ||
           mat.m[1][0] != 0.0f || mat.m[1][1] != 0.0f || mat.m[1][2] != 0.0f ||
           mat.m[2][0] != 0.0f || mat.m[2][1] != 0.0f || mat.m[2][2] != 0.0f;
}

void translate_valid_bones(animation::BoneMatrixArray& bones, const core::Vec3& delta) noexcept {
    for (auto& mat : bones) {
        if (is_valid_bone_matrix(mat)) {
            mat.m[0][3] += delta.x;
            mat.m[1][3] += delta.y;
            mat.m[2][3] += delta.z;
        }
    }
}

[[nodiscard]] bool query_enemy_bones(std::int32_t entindex, const core::Vec3& abs_origin,
                                     std::int32_t bone_mask,
                                     animation::BoneMatrixArray& out_bones) noexcept {
    const bool hitbox_only_mask = (bone_mask & ~animation::kBoneUsedByServer) == 0;
    if (g_override_active && entindex == g_override_player_idx && hitbox_only_mask) {
        out_bones = g_override_bones;
        const core::Vec3 delta{
            abs_origin.x - g_override_origin.x,
            abs_origin.y - g_override_origin.y,
            abs_origin.z - g_override_origin.z,
        };
        translate_valid_bones(out_bones, delta);
        return true;
    }

    const PlayerEntry* entry = get_entry_const(entindex);
    if (!entry || !entry->has_live_bones || entry->records.empty() || entry->records.front().dormant) {
        return false;
    }
    const core::Vec3& base_origin = entry->records.front().origin;
    const core::Vec3 delta{
        abs_origin.x - base_origin.x,
        abs_origin.y - base_origin.y,
        abs_origin.z - base_origin.z,
    };
    out_bones = entry->live_bones;
    translate_valid_bones(out_bones, delta);
    return true;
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

[[nodiscard]] float vec_len_sqr_2d(const core::Vec3& a, const core::Vec3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

[[nodiscard]] core::Vec3 calc_angle(const core::Vec3& src, const core::Vec3& dst) noexcept {
    const float dx = dst.x - src.x;
    const float dy = dst.y - src.y;
    const float dz = dst.z - src.z;
    const float hyp = std::sqrt(dx * dx + dy * dy);
    if (hyp < 1e-4f) {
        return {};
    }
    return {
        std::clamp(std::atan2(-dz, hyp) * kRadToDeg, -89.0f, 89.0f),
        normalize_yaw(std::atan2(dy, dx) * kRadToDeg),
        0.0f,
    };
}

[[nodiscard]] float get_lower_body_yaw(const sdk::PlayerEntity& player) noexcept {
    if (!g_netvars || !player.valid()) {
        return 0.0f;
    }
    const std::int32_t off = g_netvars->get_offset(
        engine::fnv1a_str("DT_CSPlayer"), engine::fnv1a_str("m_flLowerBodyYawTarget"));
    if (off <= 0) {
        return 0.0f;
    }
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + off);
}

[[nodiscard]] float get_thirdperson_recoil(const sdk::PlayerEntity& player) noexcept {
    if (!g_netvars || !player.valid()) {
        return 0.0f;
    }
    const std::int32_t off = g_netvars->get_offset(
        engine::fnv1a_str("DT_CSPlayer"), engine::fnv1a_str("m_flThirdpersonRecoil"));
    if (off <= 0) {
        return 0.0f;
    }
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + off);
}

[[nodiscard]] float get_weapon_last_shot_time(const sdk::WeaponEntity& weapon) noexcept {
    if (!g_netvars || !weapon.valid()) {
        return 0.0f;
    }
    const std::int32_t off = g_netvars->get_offset(
        engine::fnv1a_str("DT_WeaponCSBase"), engine::fnv1a_str("m_fLastShotTime"));
    if (off <= 0) {
        return 0.0f;
    }
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(weapon.raw()) + off);
}

[[nodiscard]] float get_old_simulation_time(const sdk::PlayerEntity& player) noexcept {
    if (!g_netvars || !player.valid()) {
        return 0.0f;
    }
    const std::int32_t off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_flSimulationTime"));
    if (off <= 0) {
        return 0.0f;
    }
    // m_flOldSimulationTime sits immediately after m_flSimulationTime (+0x4).
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + off + 4);
}

[[nodiscard]] float get_spawn_time(const sdk::PlayerEntity& player) noexcept {
    if (!g_netvars || !player.valid()) {
        return 0.0f;
    }
    const std::int32_t off = g_netvars->get_offset(
        engine::fnv1a_str("DT_CSPlayer"), engine::fnv1a_str("m_flHealthShotBoostExpirationTime"));
    if (off <= 0x10) {
        return 0.0f;
    }
    return *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + off - 0x0C);
}

void write_player_origin_and_bounds(const sdk::PlayerEntity& player, const core::Vec3& origin,
                                    const core::Vec3& mins, const core::Vec3& maxs) noexcept {
    if (!g_netvars || !player.valid()) {
        return;
    }
    auto* base = reinterpret_cast<std::uint8_t*>(player.raw());
    if (const std::int32_t orig_off = g_netvars->get_offset(
            engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_vecOrigin"));
        orig_off > 0) {
        *reinterpret_cast<core::Vec3*>(base + orig_off) = origin;
    }
    animation::set_abs_origin(player, origin);

    std::int32_t mins_off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_vecMins"));
    std::int32_t maxs_off = g_netvars->get_offset(
        engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_vecMaxs"));
    if (mins_off <= 0 || maxs_off <= 0) {
        const std::int32_t col = g_netvars->get_offset(
            engine::fnv1a_str("DT_BaseEntity"), engine::fnv1a_str("m_Collision"));
        const std::int32_t sub_mins = g_netvars->get_offset(
            engine::fnv1a_str("DT_CollisionProperty"), engine::fnv1a_str("m_vecMins"));
        const std::int32_t sub_maxs = g_netvars->get_offset(
            engine::fnv1a_str("DT_CollisionProperty"), engine::fnv1a_str("m_vecMaxs"));
        if (col > 0 && sub_mins >= 0 && sub_maxs >= 0) {
            mins_off = col + sub_mins;
            maxs_off = col + sub_maxs;
        }
    }
    if (mins_off > 0 && maxs_off > 0) {
        *reinterpret_cast<core::Vec3*>(base + mins_off) = mins;
        *reinterpret_cast<core::Vec3*>(base + maxs_off) = maxs;
    }
}

void capture_record(const sdk::PlayerEntity& local, const sdk::PlayerEntity& player,
                    std::int32_t index, const LagRecord* prev, LagRecord& out) noexcept {
    // Reconstructs Lagcomp_CaptureRecord (0x401980F0).
    const sdk::GlobalVarsBase* globals = g_prediction->globals();
    const float interval = globals ? globals->interval_per_tick : (1.0f / 64.0f);

    out = LagRecord{};
    out.player_index = index;
    out.record_index = prev ? (prev->record_index + 1) : 0;
    out.player = player;
    out.origin = player.origin(*g_netvars);
    out.abs_origin = player.abs_origin();
    out.velocity = player.velocity(*g_netvars);
    out.corrected_velocity = out.velocity;
    out.eye_angles = player.eye_angles(*g_netvars);
    out.clamped_eye_angles = {
        std::clamp(normalize_yaw(out.eye_angles.x), -89.0f, 89.0f),
        normalize_yaw(out.eye_angles.y),
        std::clamp(out.eye_angles.z, -50.0f, 50.0f),
    };
    if (local.valid()) {
        out.view_angles_to_local = calc_angle(out.origin, local.origin(*g_netvars));
    }
    out.flags = player.flags(*g_netvars);
    out.effects = *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + animation::kOffEffects);
    out.duck_amount = player.duck_amount(*g_netvars);
    out.duck_speed = player.duck_speed(*g_netvars);
    out.lower_body_yaw = get_lower_body_yaw(player);
    out.thirdperson_recoil = get_thirdperson_recoil(player);
    out.max_speed = player.get_player_max_speed();
    out.mins = player.mins(*g_netvars);
    out.maxs = player.maxs(*g_netvars);

    std::int32_t layer_count = 0;
    if (const auto* layers = animation::get_anim_overlays(player, &layer_count)) {
        std::memcpy(out.layers.data(), layers,
                    static_cast<std::size_t>(layer_count) * sizeof(animation::AnimationLayer));
    }
    if (const float* poses = animation::get_pose_parameters(player)) {
        std::memcpy(out.pose_params.data(), poses, sizeof(animation::PoseParamArray));
    }
    if (const auto* state = animation::get_anim_state(player)) {
        std::memcpy(&out.anim_state, state, sizeof(animation::CSGOPlayerAnimState));
        out.has_anim_state = true;
    }

    out.sim_time = player.simulation_time(*g_netvars);
    out.old_sim_time = prev ? prev->sim_time : get_old_simulation_time(player);
    out.cur_time = globals ? globals->cur_time : out.sim_time;
    const float dt = out.sim_time - out.old_sim_time;
    out.choked_ticks = std::clamp(static_cast<std::int32_t>(std::lround(dt / interval)), 1, 18);
    out.dormant = player.dormant();
    out.prev_dormant = prev ? prev->dormant : false;
    out.has_body_lean = !out.dormant && out.layers[12].weight > 0.0f;

    const sdk::WeaponEntity weapon(
        g_engine->get_client_entity_from_handle(player.active_weapon_handle(*g_netvars)));
    out.weapon = weapon.raw();
    if (weapon.valid()) {
        out.last_shot_time = get_weapon_last_shot_time(weapon);
        out.shot = prev && !out.dormant && !out.prev_dormant && prev->weapon == out.weapon &&
                   out.last_shot_time != prev->last_shot_time &&
                   out.last_shot_time > prev->sim_time && out.last_shot_time <= out.sim_time;
    }

    // Choked-tick velocity reconstruction from origin delta (0x401980F0).
    if (prev && !out.dormant && !out.prev_dormant && dt > 1e-4f) {
        const core::Vec3 delta{
            out.origin.x - prev->origin.x,
            out.origin.y - prev->origin.y,
            out.origin.z - prev->origin.z,
        };
        if (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z <= kBreakLcDistSqr) {
            out.corrected_velocity = {delta.x / dt, delta.y / dt, delta.z / dt};
        } else {
            out.broke_lc = true;
        }
    }
}

void simulate_enemy_record(PlayerEntry& entry, LagRecord& record,
                           const LagRecord* prev) noexcept {
    // Reconstructs Anim_UpdateEnemyAnimations (0x40486890).
    const sdk::PlayerEntity player = record.player;
    auto* state = animation::get_anim_state(player);
    sdk::GlobalVarsBase* globals = g_prediction->globals();
    if (!player.valid() || !state || !globals) {
        return;
    }

    std::int32_t layer_count = 0;
    auto* live_layers = animation::get_anim_overlays(player, &layer_count);
    auto* live_poses = animation::get_pose_parameters(player);
    if (!live_layers || !live_poses || layer_count <= 0) {
        return;
    }

    // Check studio hdr before touching anim state or bone matrices during early spawn.
    void* studio_hdr = *reinterpret_cast<void* const*>(
        reinterpret_cast<const std::uint8_t*>(player.raw()) + 0x2950);
    if (!studio_hdr) {
        return;
    }

    // Save live entity anim state.
    const animation::CSGOPlayerAnimState saved_state = *state;
    animation::AnimLayerArray saved_layers{};
    const std::size_t layer_bytes =
        static_cast<std::size_t>(layer_count) * sizeof(animation::AnimationLayer);
    std::memcpy(saved_layers.data(), live_layers, layer_bytes);
    animation::PoseParamArray saved_poses{};
    std::memcpy(saved_poses.data(), live_poses, sizeof(animation::PoseParamArray));
    const core::Vec3 saved_abs_origin = player.abs_origin();

    const float saved_curtime = globals->cur_time;
    const float saved_frametime = globals->frame_time;
    const float interval = globals->interval_per_tick;

    // Seed from previous record if available.
    if (prev && !prev->dormant && prev->has_anim_state) {
        std::memcpy(state, &prev->anim_state, sizeof(animation::CSGOPlayerAnimState));
        std::memcpy(live_layers, prev->layers.data(), layer_bytes);
        state->last_update_time = prev->sim_time;
    }

    const std::int32_t steps = std::clamp(record.choked_ticks, 1, 18);
    const float start_time = record.sim_time - static_cast<float>(steps - 1) * interval;
    for (std::int32_t step = 0; step < steps; ++step) {
        const float step_time = start_time + static_cast<float>(step) * interval;
        globals->cur_time = step_time;
        globals->frame_time = interval;
        state->last_update_frame = 0;
        state->last_update_time = step_time - interval;
        state->player = player.raw();
        animation::set_abs_origin(player, record.origin);
        animation::update_anim_state(state, record.clamped_eye_angles.y,
                                     record.clamped_eye_angles.x);
    }

    std::memcpy(&record.anim_state, state, sizeof(animation::CSGOPlayerAnimState));
    std::memcpy(record.pose_params.data(), live_poses, sizeof(animation::PoseParamArray));
    record.has_anim_state = true;

    record.base_bones_valid = animation::build_bone_matrix(
        player, record.origin, {0.0f, state->goal_feet_yaw, 0.0f}, record.layers,
        record.pose_params, animation::kBoneUsedByServer, record.sim_time, record.base_bones);

    // Restore live state before building resolver matrices.
    std::memcpy(state, &saved_state, sizeof(animation::CSGOPlayerAnimState));
    std::memcpy(live_layers, saved_layers.data(), layer_bytes);
    std::memcpy(live_poses, saved_poses.data(), sizeof(animation::PoseParamArray));
    animation::set_abs_origin(player, saved_abs_origin);
    globals->cur_time = saved_curtime;
    globals->frame_time = saved_frametime;

    record.is_jittering = resolver::is_jittering(entry);
    resolver::build_resolver_poses(record, true, false);
    resolver::resolve_record(entry, record);

    const std::size_t chosen_branch =
        (record.resolver_mode >= 0 &&
         static_cast<std::size_t>(record.resolver_mode) < kMaxResolverPoses &&
         record.resolver_poses[static_cast<std::size_t>(record.resolver_mode)].valid)
            ? static_cast<std::size_t>(record.resolver_mode)
            : 0u;
    const animation::PoseParamArray& render_poses =
        record.resolver_poses[chosen_branch].valid
            ? record.resolver_poses[chosen_branch].pose_params
            : record.pose_params;
    const float render_yaw = record.resolved_bones_valid
                                 ? record.resolved_yaw
                                 : record.anim_state.goal_feet_yaw;

    // Build full vertex + hitbox + attachment matrix (kBoneUsedByAnything) for DrawModel rendering
    // so non-hitbox finger/cloth/equipment vertices never collapse to world (0,0,0).
    if (animation::build_bone_matrix(player, record.origin, {0.0f, render_yaw, 0.0f},
                                     record.layers, render_poses,
                                     animation::kBoneUsedByAnything, record.sim_time,
                                     entry.live_bones)) {
        entry.has_live_bones = true;
        record.resolved_bones = entry.live_bones;
        record.resolved_bones_valid = true;
        animation::apply_bone_cache(player, entry.live_bones);
    } else if (record.resolved_bones_valid) {
        entry.live_bones = record.resolved_bones;
        entry.has_live_bones = true;
    } else if (record.base_bones_valid) {
        entry.live_bones = record.base_bones;
        entry.has_live_bones = true;
    }
}

void simulate_movement_tick(const sdk::PlayerEntity& player, core::Vec3& origin,
                            core::Vec3& velocity, std::int32_t& flags,
                            float interval) noexcept {
    // Reconstructs Lagcomp_SimulateMovementTick (0x4019B1A0).
    if (!g_trace || !g_cvars) {
        origin.x += velocity.x * interval;
        origin.y += velocity.y * interval;
        origin.z += velocity.z * interval;
        return;
    }

    const float gravity = g_cvars->get_float("sv_gravity", 800.0f);
    if ((flags & 1) == 0) {
        velocity.z -= gravity * 0.5f * interval;
    } else {
        velocity.z = 0.0f;
    }

    const core::Vec3 mins = player.mins(*g_netvars);
    const core::Vec3 maxs = player.maxs(*g_netvars);
    const core::Vec3 end{
        origin.x + velocity.x * interval,
        origin.y + velocity.y * interval,
        origin.z + velocity.z * interval,
    };

    const engine::GameTrace tr = g_trace->trace_hull(
        origin, end, mins, maxs, engine::kMaskPlayerSolid, player.raw());
    if (tr.fraction > 0.0f) {
        origin = tr.end_pos;
    }
    if (tr.fraction < 1.0f && tr.plane.normal.z > 0.7f) {
        flags |= 1;
        velocity.z = 0.0f;
    } else {
        // Check 2-unit downward ground probe.
        const core::Vec3 probe{origin.x, origin.y, origin.z - 2.0f};
        const engine::GameTrace gtr = g_trace->trace_hull(
            origin, probe, mins, maxs, engine::kMaskPlayerSolid, player.raw());
        if (gtr.fraction < 1.0f && gtr.plane.normal.z > 0.7f) {
            flags |= 1;
        } else {
            flags &= ~1;
        }
    }

    if ((flags & 1) == 0) {
        velocity.z -= gravity * 0.5f * interval;
    }
}

bool query_backtrack_bones(std::int32_t player_index,
                           visuals::BacktrackBoneRecord& out_record) noexcept {
    out_record = visuals::BacktrackBoneRecord{};
    const PlayerEntry* entry = get_entry_const(player_index);
    if (!entry || entry->records.empty() || entry->records.front().dormant) {
        return false;
    }
    const core::Vec3& live_origin = entry->records.front().origin;
    const LagRecord* oldest_valid = nullptr;
    for (const auto& rec : entry->records) {
        if (rec.broke_lc) {
            if (is_record_valid(rec)) {
                oldest_valid = &rec;
            }
            break;
        }
        if (is_record_valid(rec)) {
            oldest_valid = &rec;
        }
    }
    if (!oldest_valid || !oldest_valid->resolved_bones_valid) {
        return false;
    }
    if (vec_len_sqr_2d(oldest_valid->origin, live_origin) < 1.0f) {
        return false;
    }
    out_record.bones = oldest_valid->resolved_bones.data();
    out_record.count = static_cast<std::int32_t>(animation::kMaxBones);
    return true;
}

} // namespace

void initialize(const engine::EngineClient& eng, const engine::NetvarManager& netvars,
                const engine::CvarManager& cvars, const engine::EnginePrediction& pred,
                const engine::EngineTrace& trace) noexcept {
    g_engine = &eng;
    g_netvars = &netvars;
    g_cvars = &cvars;
    g_prediction = &pred;
    g_trace = &trace;
    reset();
    visuals::set_backtrack_query(&query_backtrack_bones);
    animation::set_enemy_bones_query(&query_enemy_bones);
}

void shutdown() noexcept {
    animation::set_enemy_bones_query(nullptr);
    visuals::set_backtrack_query(nullptr);
    reset();
    g_engine = nullptr;
    g_netvars = nullptr;
    g_cvars = nullptr;
    g_prediction = nullptr;
    g_trace = nullptr;
}

void reset() noexcept {
    g_override_active = false;
    g_override_player_idx = 0;
    for (std::size_t i = 0; i < g_entries.size(); ++i) {
        g_entries[i].index = static_cast<std::int32_t>(i);
        g_entries[i].player = sdk::PlayerEntity(nullptr);
        g_entries[i].records.clear();
        g_entries[i].has_dormant_bones = false;
        g_entries[i].has_dormant_data = false;
        g_entries[i].has_live_bones = false;
        g_entries[i].last_active_time = 0.0f;
        g_entries[i].last_dormant_origin = {};
        g_entries[i].valid_for_aimbot = false;
        g_entries[i].misses = 0;
        g_entries[i].body_lean_misses = 0;
        g_entries[i].override_mode = 0;
        g_entries[i].spawn_time = 0.0f;
    }
    resolver::reset();
}

void on_net_update_end(const sdk::PlayerEntity& local) noexcept {
    if (!g_engine || !g_netvars || !g_prediction || !g_engine->is_in_game()) {
        return;
    }

    const std::int32_t local_idx = g_engine->get_local_player();
    const std::int32_t local_team = local.valid() ? local.team(*g_netvars) : 0;
    const std::int32_t max_clients = std::clamp(g_engine->get_max_clients(), 1, 64);
    const sdk::GlobalVarsBase* globals = g_prediction->globals();
    const float cur_time = globals ? globals->cur_time : 0.0f;

    for (std::int32_t i = 1; i <= max_clients; ++i) {
        auto& entry = g_entries[static_cast<std::size_t>(i)];
        entry.index = i;

        if (i == local_idx) {
            entry.valid_for_aimbot = false;
            entry.has_dormant_data = false;
            continue;
        }

        const sdk::PlayerEntity player(g_engine->get_client_entity(i));
        if (!player.valid() || player.health(*g_netvars) <= 0 ||
            player.team(*g_netvars) == local_team) {
            entry.player = sdk::PlayerEntity(nullptr);
            entry.records.clear();
            entry.valid_for_aimbot = false;
            entry.has_live_bones = false;
            entry.has_dormant_data = false;
            entry.has_dormant_bones = false;
            continue;
        }

        const float spawn_t = get_spawn_time(player);
        if (entry.player.raw() != player.raw() || spawn_t != entry.spawn_time) {
            entry.player = player;
            entry.spawn_time = spawn_t;
            entry.records.clear();
            entry.misses = 0;
            entry.body_lean_misses = 0;
            entry.has_live_bones = false;
            entry.has_dormant_data = false;
            entry.has_dormant_bones = false;
        }

        if (player.dormant()) {
            entry.valid_for_aimbot = false;
            if (!entry.has_dormant_data) {
                if (!entry.records.empty()) {
                    const auto& rec0 = entry.records.front();
                    entry.last_dormant_origin = rec0.origin;
                    entry.has_dormant_data = true;
                    if (entry.has_live_bones) {
                        entry.dormant_bones = entry.live_bones;
                        entry.has_dormant_bones = true;
                    } else if (rec0.resolved_bones_valid) {
                        entry.dormant_bones = rec0.resolved_bones;
                        entry.has_dormant_bones = true;
                    }
                } else {
                    entry.last_dormant_origin = player.origin(*g_netvars);
                    entry.has_dormant_data = true;
                }
            }
            continue;
        }

        entry.has_dormant_data = false;
        entry.last_active_time = cur_time;

        const float sim_time = player.simulation_time(*g_netvars);
        const LagRecord* latest = entry.records.empty() ? nullptr : &entry.records.front();
        if (!latest || sim_time > latest->sim_time) {
            LagRecord rec{};
            capture_record(local, player, i, latest, rec);
            simulate_enemy_record(entry, rec, latest);

            entry.records.push_front(std::move(rec));
            while (entry.records.size() > kMaxLagRecords) {
                entry.records.pop_back();
            }
        } else if (entry.has_live_bones) {
            animation::apply_bone_cache(player, entry.live_bones);
        }

        entry.last_origin = player.origin(*g_netvars);
        entry.valid_for_aimbot = !entry.records.empty() && entry.records.front().resolved_bones_valid;
    }
}

PlayerEntry* get_entry(std::int32_t player_index) noexcept {
    if (player_index < 1 || player_index > 64) {
        return nullptr;
    }
    return &g_entries[static_cast<std::size_t>(player_index)];
}

const PlayerEntry* get_entry_const(std::int32_t player_index) noexcept {
    if (player_index < 1 || player_index > 64) {
        return nullptr;
    }
    return &g_entries[static_cast<std::size_t>(player_index)];
}

float get_lerp_time() noexcept {
    if (!g_cvars) {
        return 0.015625f;
    }
    const float cl_interp = g_cvars->get_float("cl_interp", 0.0f);
    const float cl_interp_ratio = std::max(g_cvars->get_float("cl_interp_ratio", 2.0f), 1.0f);
    const float cl_updaterate = std::max(g_cvars->get_float("cl_updaterate", 64.0f), 1.0f);
    return std::max(cl_interp, cl_interp_ratio / cl_updaterate);
}

float get_fake_ping_seconds() noexcept {
    return engine::exploits::get_fake_ping_seconds();
}

bool is_record_valid(const LagRecord& record) noexcept {
    if (!g_engine || !g_prediction || !g_cvars) {
        return false;
    }
    const sdk::GlobalVarsBase* globals = g_prediction->globals();
    if (!globals || record.dormant || !record.resolved_bones_valid) {
        return false;
    }

    const float max_unlag = g_cvars->get_float("sv_maxunlag", 0.2f);
    const float outgoing = g_engine->get_latency(0);
    const float incoming = g_engine->get_latency(1);
    const float fake_ping = get_fake_ping_seconds();
    const float lerp = get_lerp_time();
    const float correct = std::clamp(outgoing + incoming + fake_ping + lerp, 0.0f, max_unlag);

    const float target_time = record.sim_time;
    const float server_time = globals->cur_time;
    const float delta = correct - (server_time - target_time);
    return std::fabs(delta) <= 0.2f;
}

std::int32_t get_record_tick_count(const LagRecord& record) noexcept {
    if (!g_prediction || !g_prediction->globals()) {
        return 0;
    }
    const float interval = g_prediction->globals()->interval_per_tick;
    if (interval <= 0.0f) {
        return 0;
    }
    return static_cast<std::int32_t>(std::lround((record.sim_time + get_lerp_time()) / interval));
}

void collect_valid_records(std::int32_t player_index,
                         std::vector<LagRecord*>& out_records) noexcept {
    out_records.clear();
    auto* entry = get_entry(player_index);
    if (!entry || entry->records.empty()) {
        return;
    }
    for (auto& rec : entry->records) {
        if (rec.broke_lc) {
            // Once a record broke LC, older records are unreachable via backtracking.
            if (is_record_valid(rec)) {
                out_records.push_back(&rec);
            }
            break;
        }
        if (is_record_valid(rec)) {
            out_records.push_back(&rec);
        }
    }
}

bool extrapolate_record(const PlayerEntry& /*entry*/, const LagRecord& base_record,
                        std::int32_t ticks, LagRecord& out_record) noexcept {
    if (!g_prediction || !g_prediction->globals() || ticks <= 0 || !base_record.player.valid()) {
        return false;
    }

    const float interval = g_prediction->globals()->interval_per_tick;
    out_record = base_record;
    out_record.extrapolated = true;

    core::Vec3 sim_origin = base_record.origin;
    core::Vec3 sim_vel = base_record.corrected_velocity;
    std::int32_t sim_flags = base_record.flags;

    for (std::int32_t t = 0; t < ticks; ++t) {
        simulate_movement_tick(base_record.player, sim_origin, sim_vel, sim_flags, interval);
    }

    const core::Vec3 delta{
        sim_origin.x - base_record.origin.x,
        sim_origin.y - base_record.origin.y,
        sim_origin.z - base_record.origin.z,
    };

    out_record.origin = sim_origin;
    out_record.abs_origin = sim_origin;
    out_record.corrected_velocity = sim_vel;
    out_record.flags = sim_flags;
    out_record.sim_time = base_record.sim_time + static_cast<float>(ticks) * interval;

    translate_valid_bones(out_record.resolved_bones, delta);
    out_record.resolved_bones_valid = base_record.resolved_bones_valid;
    return out_record.resolved_bones_valid;
}

void backup_player(const sdk::PlayerEntity& player, PlayerBackup& out_backup) noexcept {
    out_backup = PlayerBackup{};
    if (!player.valid() || !g_netvars) {
        return;
    }
    out_backup.player = player;
    out_backup.origin = player.origin(*g_netvars);
    out_backup.abs_origin = player.abs_origin();
    out_backup.mins = player.mins(*g_netvars);
    out_backup.maxs = player.maxs(*g_netvars);
    const core::Matrix3x4* bones = nullptr;
    std::int32_t count = 0;
    if (player.cached_bone_data(bones, count) && bones && count > 0) {
        out_backup.bone_count = std::min<std::int32_t>(count, static_cast<std::int32_t>(animation::kMaxBones));
        std::memcpy(out_backup.cached_bones.data(), bones,
                    static_cast<std::size_t>(out_backup.bone_count) * sizeof(core::Matrix3x4));
    }
    out_backup.valid = true;
}

void apply_record(const LagRecord& record, bool expand_bounds) noexcept {
    if (!record.player.valid()) {
        return;
    }
    core::Vec3 mins = record.mins;
    core::Vec3 maxs = record.maxs;
    if (expand_bounds) {
        // Matches 0x4019D660 (a5 != 0): expand collision bounds by +-32 units for ray tracing.
        mins.x -= 32.0f;
        mins.y -= 32.0f;
        mins.z -= 32.0f;
        maxs.x += 32.0f;
        maxs.y += 32.0f;
        maxs.z += 32.0f;
    }
    write_player_origin_and_bounds(record.player, record.origin, mins, maxs);
    if (record.resolved_bones_valid) {
        g_override_player_idx = record.player_index;
        g_override_origin = record.origin;
        g_override_bones = record.resolved_bones;
        g_override_active = true;
        animation::apply_bone_cache(record.player, record.resolved_bones);
    } else if (record.base_bones_valid) {
        g_override_player_idx = record.player_index;
        g_override_origin = record.origin;
        g_override_bones = record.base_bones;
        g_override_active = true;
        animation::apply_bone_cache(record.player, record.base_bones);
    }
}

void restore_player(const PlayerBackup& backup) noexcept {
    g_override_active = false;
    g_override_player_idx = 0;
    if (!backup.valid || !backup.player.valid()) {
        return;
    }
    write_player_origin_and_bounds(backup.player, backup.origin, backup.mins, backup.maxs);
    animation::set_abs_origin(backup.player, backup.abs_origin);
    if (backup.bone_count > 0) {
        animation::apply_bone_cache(backup.player, backup.cached_bones, backup.bone_count);
    }
}

} // namespace primordial::lagcomp
