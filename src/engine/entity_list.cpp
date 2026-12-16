#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/interfaces.hpp"

#include <cstddef>

namespace primordial::engine {

namespace {
template <typename Fn>
Fn get_vfunc(void* instance, std::size_t index) noexcept {
    void** vtable = *reinterpret_cast<void***>(instance);
    return reinterpret_cast<Fn>(vtable[index]);
}
} // namespace

bool EngineClient::initialize() noexcept {
    engine_ = get_interface("engine.dll", "VEngineClient014");
    entity_list_ = get_interface("client.dll", "VClientEntityList003");
    return engine_ != nullptr && entity_list_ != nullptr;
}

std::int32_t EngineClient::get_local_player() const noexcept {
    if (!engine_) {
        return -1;
    }
    using Fn = std::int32_t(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 12)(engine_);
}

bool EngineClient::is_in_game() const noexcept {
    if (!engine_) {
        return false;
    }
    using Fn = bool(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 26)(engine_);
}

bool EngineClient::is_connected() const noexcept {
    if (!engine_) {
        return false;
    }
    using Fn = bool(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 27)(engine_);
}

void* EngineClient::get_client_entity(std::int32_t index) const noexcept {
    if (!entity_list_) {
        return nullptr;
    }
    using Fn = void*(__thiscall*)(void*, std::int32_t);
    return get_vfunc<Fn>(entity_list_, 3)(entity_list_, index);
}

void* EngineClient::get_client_entity_from_handle(std::uint32_t handle) const noexcept {
    if (!entity_list_ || handle == 0xFFFFFFFFu) {
        return nullptr;
    }
    using Fn = void*(__thiscall*)(void*, std::uint32_t);
    return get_vfunc<Fn>(entity_list_, 4)(entity_list_, handle);
}

bool EngineClient::get_player_info(std::int32_t index, PlayerInfo& out) const noexcept {
    if (!engine_) {
        return false;
    }
    using Fn = bool(__thiscall*)(void*, std::int32_t, PlayerInfo*);
    return get_vfunc<Fn>(engine_, 8)(engine_, index, &out);
}

const float* EngineClient::world_to_screen_matrix() const noexcept {
    if (!engine_) {
        return nullptr;
    }
    using Fn = const float*(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 37)(engine_);
}

void EngineClient::get_screen_size(std::int32_t& w, std::int32_t& h) const noexcept {
    if (!engine_) {
        w = 0;
        h = 0;
        return;
    }
    using Fn = void(__thiscall*)(void*, std::int32_t&, std::int32_t&);
    get_vfunc<Fn>(engine_, 5)(engine_, w, h);
}

void EngineClient::get_view_angles(core::Vec3& out) const noexcept {
    if (!engine_) {
        out = {};
        return;
    }
    using Fn = void(__thiscall*)(void*, core::Vec3&);
    get_vfunc<Fn>(engine_, 18)(engine_, out);
}

void EngineClient::set_view_angles(const core::Vec3& angles) const noexcept {
    if (!engine_) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const core::Vec3&);
    get_vfunc<Fn>(engine_, 19)(engine_, angles);
}

void* EngineClient::get_net_channel_info() const noexcept {
    if (!engine_) {
        return nullptr;
    }
    using Fn = void*(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 78)(engine_);
}

float EngineClient::get_latency(std::int32_t flow) const noexcept {
    void* nci = get_net_channel_info();
    if (!nci) {
        return 0.0f;
    }
    using Fn = float(__thiscall*)(void*, std::int32_t);
    return get_vfunc<Fn>(nci, 9)(nci, flow);
}

std::int32_t EngineClient::get_max_clients() const noexcept {
    if (!engine_) {
        return 64;
    }
    using Fn = std::int32_t(__thiscall*)(void*);
    return get_vfunc<Fn>(engine_, 20)(engine_);
}

std::int32_t EngineClient::get_highest_entity_index() const noexcept {
    if (!entity_list_) {
        return 64;
    }
    using Fn = std::int32_t(__thiscall*)(void*);
    return get_vfunc<Fn>(entity_list_, 6)(entity_list_);
}

std::int32_t EngineClient::get_player_for_user_id(std::int32_t user_id) const noexcept {
    if (!engine_) {
        return 0;
    }
    using Fn = std::int32_t(__thiscall*)(void*, std::int32_t);
    return get_vfunc<Fn>(engine_, 9)(engine_, user_id);
}

void EngineClient::execute_client_cmd(const char* cmd) const noexcept {
    if (!engine_ || !cmd || !cmd[0]) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const char*, bool);
    get_vfunc<Fn>(engine_, 114)(engine_, cmd, false);
}

} // namespace primordial::engine
