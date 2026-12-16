#pragma once

#include "primordial/core/types.hpp"

#include <cstdint>

namespace primordial::engine {

constexpr std::uint32_t kMaskPlayerSolid = 0x0201400Bu;
constexpr std::uint32_t kMaskSolidBrushOnly = 0x0000400Bu;
constexpr std::int32_t kCollisionGroupPlayerMovement = 8;

struct alignas(16) VectorAligned : core::Vec3 {
    float w{0.0f};

    VectorAligned() noexcept = default;
    explicit VectorAligned(const core::Vec3& v) noexcept : core::Vec3{v.x, v.y, v.z}, w(0.0f) {}
    VectorAligned(float vx, float vy, float vz) noexcept : core::Vec3{vx, vy, vz}, w(0.0f) {}
};

struct Ray_t {
    VectorAligned start{};
    VectorAligned delta{};
    VectorAligned start_offset{};
    VectorAligned extents{};
    const core::Matrix3x4* world_axis_transform{nullptr};
    bool is_ray{true};
    bool is_swept{false};

    void init(const core::Vec3& src, const core::Vec3& dst) noexcept;
    void init(const core::Vec3& src, const core::Vec3& dst, const core::Vec3& mins,
              const core::Vec3& maxs) noexcept;
};

struct CPlane {
    core::Vec3 normal{};
    float dist{0.0f};
    std::uint8_t type{0};
    std::uint8_t signbits{0};
    std::uint8_t pad[2]{};
};

struct CSurface {
    const char* name{nullptr};
    std::int16_t surface_props{0};
    std::uint16_t flags{0};
};

// Matches Source engine CGameTrace (0x54 = 84 bytes, verified at 0x401ceb0c).
struct GameTrace {
    core::Vec3 start_pos{};
    core::Vec3 end_pos{};
    CPlane plane{};
    float fraction{1.0f};
    std::int32_t contents{0};
    std::uint16_t disp_flags{0};
    bool all_solid{false};
    bool start_solid{false};
    float fraction_left_solid{0.0f};
    CSurface surface{};
    std::int32_t hitgroup{0};
    std::int16_t physics_bone{0};
    std::uint16_t world_surface_index{0};
    void* hit_entity{nullptr};
    std::int32_t hitbox{0};
};

static_assert(sizeof(GameTrace) == 0x54, "GameTrace size must match Source CGameTrace (84 bytes)");

class ITraceFilter {
public:
    virtual bool should_hit_entity(void* entity, std::int32_t contents_mask) = 0;
    virtual std::int32_t get_trace_type() const = 0;
};

class TraceFilterSimple final : public ITraceFilter {
public:
    explicit TraceFilterSimple(void* skip = nullptr,
                               std::int32_t collision_group = kCollisionGroupPlayerMovement) noexcept
        : skip_(skip), collision_group_(collision_group) {}

    bool should_hit_entity(void* entity, std::int32_t /*contents_mask*/) override {
        return entity != skip_;
    }

    std::int32_t get_trace_type() const override { return 0; }

private:
    void* skip_{nullptr};
    std::int32_t collision_group_{kCollisionGroupPlayerMovement};
};

class EngineTrace {
public:
    bool initialize() noexcept;

    [[nodiscard]] bool valid() const noexcept { return trace_ != nullptr; }

    void trace_ray(const Ray_t& ray, std::uint32_t mask, ITraceFilter* filter,
                   GameTrace& out_trace) const noexcept;
    void clip_ray_to_entity(const Ray_t& ray, std::uint32_t mask, void* entity,
                            GameTrace& out_trace) const noexcept;
    [[nodiscard]] std::int32_t get_point_contents(const core::Vec3& pos,
                                                  std::uint32_t mask = 0xFFFFFFFFu) const noexcept;

    [[nodiscard]] GameTrace trace_hull(const core::Vec3& start, const core::Vec3& end,
                                       const core::Vec3& mins, const core::Vec3& maxs,
                                       std::uint32_t mask, void* ignore_entity) const noexcept;

private:
    void* trace_{nullptr};
};

} // namespace primordial::engine
