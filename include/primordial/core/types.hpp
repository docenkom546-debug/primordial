#pragma once

#include <cstdint>

static_assert(sizeof(void*) == 4, "primordial_reconstructed targets 32-bit x86 CS:GO");

namespace primordial::core {

struct Vec3 {
    float x{};
    float y{};
    float z{};
};

struct Matrix3x4 {
    float m[3][4]{};
};

// Matches sub_4647F0 FNV-1a 32-bit hash over a 32-bit identifier.
constexpr std::uint32_t fnv1a_u32(std::uint32_t value) noexcept {
    constexpr std::uint32_t offset_basis = 0x811C9DC5u;
    constexpr std::uint32_t prime = 16777619u;
    std::uint32_t hash = offset_basis;
    for (int i = 0; i < 4; ++i) {
        hash = (hash ^ ((value >> (i * 8)) & 0xFFu)) * prime;
    }
    return hash;
}

} // namespace primordial::core
