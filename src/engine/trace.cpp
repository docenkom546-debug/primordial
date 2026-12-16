#include "primordial/engine/trace.hpp"
#include "primordial/engine/interfaces.hpp"

#include <cmath>
#include <cstddef>

namespace primordial::engine {

void Ray_t::init(const core::Vec3& src, const core::Vec3& dst) noexcept {
    delta = VectorAligned{dst.x - src.x, dst.y - src.y, dst.z - src.z};
    const float len_sq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    is_swept = (len_sq != 0.0f);
    extents = VectorAligned{};
    world_axis_transform = nullptr;
    is_ray = true;
    start_offset = VectorAligned{};
    start = VectorAligned{src};
}

void Ray_t::init(const core::Vec3& src, const core::Vec3& dst, const core::Vec3& mins,
                 const core::Vec3& maxs) noexcept {
    delta = VectorAligned{dst.x - src.x, dst.y - src.y, dst.z - src.z};
    world_axis_transform = nullptr;
    const float len_sq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
    is_swept = (len_sq != 0.0f);

    extents = VectorAligned{maxs.x - mins.x, maxs.y - mins.y, maxs.z - mins.z};
    extents.x *= 0.5f;
    extents.y *= 0.5f;
    extents.z *= 0.5f;

    const float ext_sq =
        extents.x * extents.x + extents.y * extents.y + extents.z * extents.z;
    is_ray = (ext_sq < 1e-6f);

    start_offset = VectorAligned{mins.x + maxs.x, mins.y + maxs.y, mins.z + maxs.z};
    start_offset.x *= 0.5f;
    start_offset.y *= 0.5f;
    start_offset.z *= 0.5f;

    start = VectorAligned{src.x + start_offset.x, src.y + start_offset.y,
                          src.z + start_offset.z};
    start_offset.x *= -1.0f;
    start_offset.y *= -1.0f;
    start_offset.z *= -1.0f;
}

bool EngineTrace::initialize() noexcept {
    trace_ = get_interface("engine.dll", "EngineTraceClient004");
    return trace_ != nullptr;
}

void EngineTrace::trace_ray(const Ray_t& ray, std::uint32_t mask, ITraceFilter* filter,
                            GameTrace& out_trace) const noexcept {
    out_trace = GameTrace{};
    if (!trace_) {
        return;
    }
    void** vtable = *reinterpret_cast<void***>(trace_);
    if (!vtable || !vtable[5]) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const Ray_t&, std::uint32_t, ITraceFilter*, GameTrace*);
    reinterpret_cast<Fn>(vtable[5])(trace_, ray, mask, filter, &out_trace);
}

void EngineTrace::clip_ray_to_entity(const Ray_t& ray, std::uint32_t mask, void* entity,
                                     GameTrace& out_trace) const noexcept {
    out_trace = GameTrace{};
    if (!trace_ || !entity) {
        return;
    }
    void** vtable = *reinterpret_cast<void***>(trace_);
    if (!vtable || !vtable[3]) {
        return;
    }
    using Fn = void(__thiscall*)(void*, const Ray_t&, std::uint32_t, void*, GameTrace*);
    reinterpret_cast<Fn>(vtable[3])(trace_, ray, mask, entity, &out_trace);
}

std::int32_t EngineTrace::get_point_contents(const core::Vec3& pos,
                                             std::uint32_t mask) const noexcept {
    if (!trace_) {
        return 0;
    }
    void** vtable = *reinterpret_cast<void***>(trace_);
    if (!vtable || !vtable[0]) {
        return 0;
    }
    using Fn = std::int32_t(__thiscall*)(void*, const core::Vec3&, std::uint32_t, void**);
    return reinterpret_cast<Fn>(vtable[0])(trace_, pos, mask, nullptr);
}

GameTrace EngineTrace::trace_hull(const core::Vec3& start, const core::Vec3& end,
                                  const core::Vec3& mins, const core::Vec3& maxs,
                                  std::uint32_t mask, void* ignore_entity) const noexcept {
    GameTrace tr{};
    if (!trace_) {
        tr.fraction = 1.0f;
        return tr;
    }
    Ray_t ray{};
    ray.init(start, end, mins, maxs);
    TraceFilterSimple filter{ignore_entity, kCollisionGroupPlayerMovement};
    trace_ray(ray, mask, &filter, tr);
    return tr;
}

} // namespace primordial::engine
