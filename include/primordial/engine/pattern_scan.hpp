#pragma once

#include <cstdint>

namespace primordial::engine {

std::uintptr_t find_pattern(const char* module_name, const char* ida_pattern) noexcept;

} // namespace primordial::engine
