#include "primordial/client/application.hpp"
#include "primordial/engine/client_hooks.hpp"
#include "primordial/render/dx9_hooks.hpp"

#include <cstdio>
#include <cstring>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace primordial::client {

namespace {

void* g_veh_handle = nullptr;

void write_crash_trace_line(const char* text, bool truncate = false) noexcept {
    if (!text) {
        return;
    }
    char appdata[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    char dir[MAX_PATH]{};
    if (len > 0 && len + 32 < MAX_PATH) {
        std::snprintf(dir, sizeof(dir), "%s\\primordial_reconstructed", appdata);
    } else {
        std::snprintf(dir, sizeof(dir), ".");
    }
    CreateDirectoryA(dir, nullptr);
    char path[MAX_PATH]{};
    std::snprintf(path, sizeof(path), "%s\\crash_trace.log", dir);

    const DWORD disp = truncate ? CREATE_ALWAYS : OPEN_ALWAYS;
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, disp,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    if (!truncate) {
        SetFilePointer(h, 0, nullptr, FILE_END);
    }
    DWORD written = 0;
    WriteFile(h, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
}

void describe_addr(std::uintptr_t addr, char* out, std::size_t out_sz) noexcept {
    HMODULE mod = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &mod) &&
        mod) {
        char mod_path[MAX_PATH]{};
        GetModuleFileNameA(mod, mod_path, MAX_PATH);
        const char* base_name = std::strrchr(mod_path, '\\');
        base_name = base_name ? (base_name + 1) : mod_path;
        std::snprintf(out, out_sz, "%s+0x%X", base_name,
                      static_cast<unsigned>(addr - reinterpret_cast<std::uintptr_t>(mod)));
    } else {
        std::snprintf(out, out_sz, "0x%08X", static_cast<unsigned>(addr));
    }
}

LONG CALLBACK veh_crash_logger(EXCEPTION_POINTERS* ep) noexcept {
    if (!ep || !ep->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    // Ignore benign C++ / thread-naming / debugger exceptions; log fatal crashes only.
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_IN_PAGE_ERROR &&
        code != 0xC0000409u) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    static volatile LONG s_logged = 0;
    if (InterlockedCompareExchange(&s_logged, 1, 0) != 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    char loc[128]{};
    describe_addr(reinterpret_cast<std::uintptr_t>(ep->ExceptionRecord->ExceptionAddress), loc,
                  sizeof(loc));

    char buf[2048]{};
    int pos = std::snprintf(
        buf, sizeof(buf),
        "[FATAL] code=0x%08lX addr=%s (0x%08X) eax=0x%08lX ecx=0x%08lX edx=0x%08lX esp=0x%08lX ebp=0x%08lX\r\n",
        code, loc,
        static_cast<unsigned>(
            reinterpret_cast<std::uintptr_t>(ep->ExceptionRecord->ExceptionAddress)),
        ep->ContextRecord ? ep->ContextRecord->Eax : 0ul,
        ep->ContextRecord ? ep->ContextRecord->Ecx : 0ul,
        ep->ContextRecord ? ep->ContextRecord->Edx : 0ul,
        ep->ContextRecord ? ep->ContextRecord->Esp : 0ul,
        ep->ContextRecord ? ep->ContextRecord->Ebp : 0ul);

    if (ep->ContextRecord && ep->ContextRecord->Esp != 0 && pos > 0) {
        const auto* sp = reinterpret_cast<const std::uintptr_t*>(
            static_cast<std::uintptr_t>(ep->ContextRecord->Esp));
        int hits = 0;
        for (int i = 0; i < 64 && hits < 14 && pos < static_cast<int>(sizeof(buf)) - 128; ++i) {
            const std::uintptr_t val = sp[i];
            if (val < 0x10000u) {
                continue;
            }
            HMODULE hm = nullptr;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(val), &hm) &&
                hm) {
                char frame[128]{};
                describe_addr(val, frame, sizeof(frame));
                pos += std::snprintf(buf + pos, sizeof(buf) - static_cast<std::size_t>(pos),
                                     "  stk[+%02X]=%s\r\n", i * 4, frame);
                ++hits;
            }
        }
    }
    write_crash_trace_line(buf, false);
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

Application::Application(void* module_handle) noexcept : module_(module_handle) {}

Application::~Application() {
    shutdown();
}

bool Application::initialize() noexcept {
    write_crash_trace_line("[stage] init_begin\r\n", true);
    if (!g_veh_handle) {
        g_veh_handle = AddVectoredExceptionHandler(1, &veh_crash_logger);
    }
    if (!module_) {
        return false;
    }
    if (!hooks_.initialize()) {
        write_crash_trace_line("[stage] hooks_init_fail\r\n");
        return false;
    }
    write_crash_trace_line("[stage] hooks_init_ok\r\n");
    if (!render::install_dx9_hooks(hooks_)) {
        write_crash_trace_line("[stage] dx9_hooks_fail\r\n");
        hooks_.shutdown();
        render::uninstall_dx9_hooks();
        return false;
    }
    write_crash_trace_line("[stage] dx9_hooks_ok\r\n");
    if (!engine::install_client_hooks(hooks_)) {
        write_crash_trace_line("[stage] client_hooks_fail\r\n");
        hooks_.shutdown();
        render::uninstall_dx9_hooks();
        return false;
    }
    write_crash_trace_line("[stage] client_hooks_ok\r\n");
    if (!hooks_.enable_all()) {
        write_crash_trace_line("[stage] enable_all_fail\r\n");
        hooks_.shutdown();
        render::uninstall_dx9_hooks();
        return false;
    }
    write_crash_trace_line("[stage] enable_all_ok\r\n");
    initialized_.store(true, std::memory_order_release);
    return true;
}

void Application::shutdown(bool process_terminating) noexcept {
    if (!initialized_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (!process_terminating) {
        engine::shutdown_client_hooks();
        hooks_.shutdown();
        render::uninstall_dx9_hooks();
        if (g_veh_handle) {
            RemoveVectoredExceptionHandler(g_veh_handle);
            g_veh_handle = nullptr;
        }
    }
    registry_.clear();
}

} // namespace primordial::client
