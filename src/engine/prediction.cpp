#include "primordial/engine/prediction.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/engine/pattern_scan.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>

namespace primordial::engine {

namespace {

constexpr std::int32_t kFlFrozen = (1 << 6);

template <typename Fn>
Fn get_vfunc(void* instance, std::size_t index) noexcept {
    void** vtable = *reinterpret_cast<void***>(instance);
    return reinterpret_cast<Fn>(vtable[index]);
}

} // namespace

bool EnginePrediction::initialize() noexcept {
    prediction_ = get_interface("client.dll", "VClientPrediction001");
    game_movement_ = get_interface("client.dll", "GameMovement001");

    if (const std::uintptr_t mh_addr = find_pattern(
            "client.dll", "8B 0D ? ? ? ? 8B 45 ? 51 8B D4 89 02 8B 01");
        mh_addr != 0) {
        move_helper_ptr_ = *reinterpret_cast<void***>(mh_addr + 2);
    }

    if (const std::uintptr_t md5_addr =
            find_pattern("client.dll", "55 8B EC 83 E4 F8 83 EC 70 6A");
        md5_addr != 0) {
        md5_pseudo_random_ = reinterpret_cast<Md5PseudoRandomFn>(md5_addr);
    }

    // Verified in CS:GO 1.38.8.1 client.dll CPrediction::RunCommand (0x10343c3f):
    // -46: m_pCurrentCommand, -17: nPredictionRandomSeed, -4: gpGlobals, +5: g_pPredictionPlayer
    if (const std::uintptr_t pred_sig = find_pattern("client.dll", "0F 5B C0 89 35");
        pred_sig != 0) {
        current_cmd_offset_ = *reinterpret_cast<const std::int32_t*>(pred_sig - 46);
        prediction_random_seed_ = *reinterpret_cast<std::int32_t**>(pred_sig - 17);
        globals_ptr_ = *reinterpret_cast<sdk::GlobalVarsBase***>(pred_sig - 4);
        prediction_player_ = *reinterpret_cast<void***>(pred_sig + 5);
    }

    // Verified in CS:GO 1.38.8.1 client.dll C_WeaponCSBase::GetCSWpnData (0x1043c896)
    if (const std::uintptr_t ws_addr = find_pattern("client.dll", "C3 8B 01 56 8B 35");
        ws_addr != 0) {
        weapon_system_ = *reinterpret_cast<void**>(ws_addr + 6);
    }

    // Verified in CS:GO 1.38.8.1 client.dll RestoreEntityToPredictedFrame (0x10344610):
    // StorePredictionResults was at 0x10344440 ("56 57 8D 1C C5" - 10);
    // "33 F6 8B 04 9D" matches uniquely at 0x1034464F (0x3F = 63 bytes into 0x10344610).
    if (const std::uintptr_t restore_addr = find_pattern("client.dll", "33 F6 8B 04 9D");
        restore_addr != 0) {
        restore_predicted_frame_ =
            reinterpret_cast<RestoreEntityToPredictedFrameFn>(restore_addr - 63);
    }

    return valid();
}

bool EnginePrediction::valid() const noexcept {
    return prediction_ != nullptr && game_movement_ != nullptr && move_helper_ptr_ != nullptr &&
           globals_ptr_ != nullptr && *globals_ptr_ != nullptr &&
           prediction_random_seed_ != nullptr && prediction_player_ != nullptr &&
           md5_pseudo_random_ != nullptr;
}

sdk::GlobalVarsBase* EnginePrediction::globals() const noexcept {
    return globals_ptr_ ? *globals_ptr_ : nullptr;
}

const void* EnginePrediction::get_weapon_info(std::int16_t item_def_index) const noexcept {
    if (!weapon_system_) {
        return nullptr;
    }
    void** vtable = *reinterpret_cast<void***>(weapon_system_);
    if (!vtable || !vtable[2]) {
        return nullptr;
    }
    using Fn = const void*(__thiscall*)(void*, std::uint32_t);
    return get_vfunc<Fn>(weapon_system_, 2)(weapon_system_,
                                            static_cast<std::uint16_t>(item_def_index));
}

std::int32_t EnginePrediction::weapon_type(const void* weapon_info) noexcept {
    if (!weapon_info) {
        return -1;
    }
    return *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<const std::uint8_t*>(weapon_info) + 0xC8);
}

float EnginePrediction::weapon_cycle_time(const void* weapon_info) noexcept {
    if (!weapon_info) {
        return 0.0f;
    }
    const float cycle = *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(weapon_info) + 0xDC);
    return (std::isfinite(cycle) && cycle > 0.0f && cycle < 10.0f) ? cycle : 0.0f;
}

float EnginePrediction::weapon_max_speed(const void* weapon_info,
                                         std::int32_t weapon_mode) noexcept {
    if (!weapon_info) {
        return 250.0f;
    }
    const std::size_t slot = (weapon_mode == 1) ? 1u : 0u;
    const float spd = *reinterpret_cast<const float*>(
        reinterpret_cast<const std::uint8_t*>(weapon_info) + 0x134 + slot * sizeof(float));
    return (spd > 1.0f) ? spd : 250.0f;
}

core::Vec3 EnginePrediction::player_mins(bool ducked) noexcept {
    (void)ducked;
    return core::Vec3{-16.0f, -16.0f, 0.0f};
}

core::Vec3 EnginePrediction::player_maxs(bool ducked) noexcept {
    return ducked ? core::Vec3{16.0f, 16.0f, 54.0f} : core::Vec3{16.0f, 16.0f, 72.0f};
}

void EnginePrediction::save_backup(sdk::PlayerEntity local, const NetvarManager& netvars,
                                   const sdk::UserCmd* cmd) noexcept {
    backup_ = PredictionBackup{};
    frame_active_ = false;
    prediction_ran_ = false;
    if (!local.valid() || !cmd || !valid()) {
        return;
    }

    sdk::GlobalVarsBase* gv = globals();
    if (!gv) {
        return;
    }

    saved_cur_time_ = gv->cur_time;
    saved_frame_time_ = gv->frame_time;
    const auto* pred_bytes = reinterpret_cast<const std::uint8_t*>(prediction_);
    saved_in_prediction_ = (*reinterpret_cast<const bool*>(pred_bytes + 0x08));
    saved_first_time_predicted_ = (*reinterpret_cast<const bool*>(pred_bytes + 0x09));

    backup_.flags = local.flags(netvars);
    backup_.move_type = local.move_type();
    backup_.origin = local.origin(netvars);
    backup_.velocity = local.velocity(netvars);
    backup_.view_offset = local.view_offset(netvars);
    backup_.view_angles = cmd->view_angles;
    backup_.forward_move = cmd->forward_move;
    backup_.side_move = cmd->side_move;
    backup_.up_move = cmd->up_move;
    backup_.buttons = cmd->buttons;
    backup_.duck_amount = local.duck_amount(netvars);
    backup_.duck_speed = local.duck_speed(netvars);
    backup_.surface_friction = local.surface_friction();
    backup_.tick_base = local.tick_base(netvars);
    backup_.cur_time = saved_cur_time_;
    backup_.frame_time = saved_frame_time_;
    backup_.in_prediction = saved_in_prediction_;
    backup_.is_first_time_predicted = saved_first_time_predicted_;
    backup_.valid = true;

    frame_active_ = true;
}

void EnginePrediction::begin_frame(sdk::PlayerEntity local, const NetvarManager& netvars,
                                   sdk::UserCmd* cmd) noexcept {
    save_backup(local, netvars, cmd);
    if (frame_active_) {
        run_prediction(local, netvars, cmd, true);
    }
}

void EnginePrediction::run_prediction(sdk::PlayerEntity local, const NetvarManager& netvars,
                                      sdk::UserCmd* cmd, bool step_tick) noexcept {
    if (!local.valid() || !cmd || !valid()) {
        return;
    }
    sdk::GlobalVarsBase* gv = globals();
    void* move_helper = *move_helper_ptr_;
    if (!gv || !move_helper) {
        return;
    }

    auto* pred_bytes = reinterpret_cast<std::uint8_t*>(prediction_);
    *reinterpret_cast<bool*>(pred_bytes + 0x08) = true; // m_bInPrediction

    if (current_cmd_offset_ > 0) {
        *reinterpret_cast<sdk::UserCmd**>(
            reinterpret_cast<std::uint8_t*>(local.raw()) + current_cmd_offset_) = cmd;
    }
    *prediction_player_ = local.raw();
    *prediction_random_seed_ =
        static_cast<std::int32_t>(md5_pseudo_random_(static_cast<std::uint32_t>(cmd->command_number)) &
                                  0x7FFFFFFFu);

    if (local.flags(netvars) & kFlFrozen) {
        cmd->forward_move = 0.0f;
        cmd->side_move = 0.0f;
        cmd->up_move = 0.0f;
        cmd->buttons = 0;
        cmd->impulse = 0;
    }

    const std::int32_t pre_tick = local.tick_base(netvars);
    gv->cur_time = static_cast<float>(pre_tick) * gv->interval_per_tick;
    gv->frame_time = gv->interval_per_tick;

    const bool orig_predicted = cmd->has_been_predicted;
    if (!orig_predicted) {
        cmd->has_been_predicted = true;
    }

    using SetHostFn = void(__thiscall*)(void*, void*);
    using TrackFn = void(__thiscall*)(void*, void*);
    using SetupMoveFn = void(__thiscall*)(void*, void*, sdk::UserCmd*, void*, void*);
    using ProcessMovementFn = void(__thiscall*)(void*, void*, void*);
    using FinishMoveFn = void(__thiscall*)(void*, void*, sdk::UserCmd*, void*);

    get_vfunc<SetHostFn>(move_helper, 1)(move_helper, local.raw());
    get_vfunc<TrackFn>(game_movement_, 3)(game_movement_, local.raw());

    std::memset(&move_data_, 0, sizeof(move_data_));
    get_vfunc<SetupMoveFn>(prediction_, 20)(prediction_, local.raw(), cmd, move_helper, &move_data_);
    get_vfunc<ProcessMovementFn>(game_movement_, 1)(game_movement_, local.raw(), &move_data_);
    get_vfunc<FinishMoveFn>(prediction_, 21)(prediction_, local.raw(), cmd, &move_data_);
    get_vfunc<TrackFn>(game_movement_, 4)(game_movement_, local.raw());

    cmd->has_been_predicted = orig_predicted;
    if (step_tick && local.tick_base(netvars) != pre_tick) {
        local.set_tick_base(netvars, local.tick_base(netvars) - 1);
    }

    get_vfunc<SetHostFn>(move_helper, 1)(move_helper, nullptr);
    *reinterpret_cast<bool*>(pred_bytes + 0x08) = false;
    prediction_ran_ = true;
}

void EnginePrediction::restore_entity_state(sdk::PlayerEntity local) const noexcept {
    if (!local.valid() || !prediction_ || !restore_predicted_frame_) {
        return;
    }
    const std::int32_t commands_predicted = *reinterpret_cast<const std::int32_t*>(
        reinterpret_cast<const std::uint8_t*>(prediction_) + 0x1C);
    // C_BaseEntity::m_pOriginalData (+0x92C in CS:GO 1.38.8.1 client.dll sub_101EC950)
    // must be allocated before calling RestoreEntityToPredictedFrame(0, frame).
    const void* orig_data = *reinterpret_cast<const void* const*>(
        reinterpret_cast<const std::uint8_t*>(local.raw()) + 0x92C);
    if (commands_predicted >= 0 && orig_data != nullptr) {
        restore_predicted_frame_(0, commands_predicted - 1);
    }
}

void EnginePrediction::repredict(sdk::PlayerEntity local, const NetvarManager& netvars,
                                 sdk::UserCmd* cmd) noexcept {
    if (!local.valid() || !cmd || !valid()) {
        return;
    }

    restore_entity_state(local);
    run_prediction(local, netvars, cmd, true);
}

void EnginePrediction::end_frame(sdk::PlayerEntity local, const NetvarManager& /*netvars*/) noexcept {
    if (!frame_active_ || !valid()) {
        return;
    }
    if (prediction_ran_) {
        restore_entity_state(local);
    }
    if (local.valid() && current_cmd_offset_ > 0) {
        *reinterpret_cast<sdk::UserCmd**>(
            reinterpret_cast<std::uint8_t*>(local.raw()) + current_cmd_offset_) = nullptr;
    }
    if (prediction_random_seed_) {
        *prediction_random_seed_ = -1;
    }
    if (prediction_player_) {
        *prediction_player_ = nullptr;
    }
    if (sdk::GlobalVarsBase* gv = globals()) {
        gv->cur_time = saved_cur_time_;
        gv->frame_time = saved_frame_time_;
    }
    auto* pred_bytes = reinterpret_cast<std::uint8_t*>(prediction_);
    *reinterpret_cast<bool*>(pred_bytes + 0x08) = saved_in_prediction_;
    *reinterpret_cast<bool*>(pred_bytes + 0x09) = saved_first_time_predicted_;
    prediction_ran_ = false;
    frame_active_ = false;
}

} // namespace primordial::engine
