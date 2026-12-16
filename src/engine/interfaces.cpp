#include "primordial/engine/interfaces.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace primordial::engine {

namespace {
using CreateInterfaceFn = void*(__cdecl*)(const char* name, int* return_code);
} // namespace

std::uintptr_t get_module_base(const char* module_name) noexcept {
    if (!module_name) {
        return 0;
    }
    return reinterpret_cast<std::uintptr_t>(GetModuleHandleA(module_name));
}

void* get_interface(const char* module_name, const char* interface_name) noexcept {
    if (!module_name || !interface_name) {
        return nullptr;
    }
    HMODULE mod = GetModuleHandleA(module_name);
    if (!mod) {
        return nullptr;
    }
    const auto create_iface =
        reinterpret_cast<CreateInterfaceFn>(GetProcAddress(mod, "CreateInterface"));
    if (!create_iface) {
        return nullptr;
    }
    int status = 0;
    return create_iface(interface_name, &status);
}

} // namespace primordial::engine
