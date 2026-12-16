#pragma once

#include "primordial/core/types.hpp"

#include <cstdint>
#include <stdexcept>
#include <unordered_map>

namespace primordial::core {

struct Fnv1aU32Hash {
    std::size_t operator()(std::uint32_t key) const noexcept {
        return static_cast<std::size_t>(fnv1a_u32(key));
    }
};

// Reconstructed from sub_404647F0 / sub_4014E8C0:
// FNV-1a keyed lookup table returning mapped pointer or throwing on miss.
template <typename T>
class Registry {
public:
    void insert(std::uint32_t id, T value) {
        entries_[id] = value;
    }

    [[nodiscard]] T find_or_null(std::uint32_t id) const noexcept {
        const auto it = entries_.find(id);
        return it != entries_.end() ? it->second : T{};
    }

    [[nodiscard]] T get_or_throw(std::uint32_t id) const {
        const auto it = entries_.find(id);
        if (it == entries_.end()) {
            throw std::out_of_range("primordial::core::Registry: missing entry id");
        }
        return it->second;
    }

    void clear() noexcept {
        entries_.clear();
    }

private:
    std::unordered_map<std::uint32_t, T, Fnv1aU32Hash> entries_;
};

} // namespace primordial::core
