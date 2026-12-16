#pragma once

#include <cstdint>

namespace primordial::engine {

void* get_interface(const char* module_name, const char* interface_name) noexcept;
std::uintptr_t get_module_base(const char* module_name) noexcept;

} // namespace primordial::engine
