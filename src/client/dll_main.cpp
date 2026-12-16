#include "primordial/client/application.hpp"

#include <atomic>
#include <memory>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {

std::atomic<primordial::client::DllStatus> g_status{primordial::client::DllStatus::initializing};
std::unique_ptr<primordial::client::Application> g_app;

DWORD WINAPI init_thread(void* module_param) noexcept {
    HMODULE worker_ref = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            reinterpret_cast<LPCWSTR>(&init_thread), &worker_ref)) {
        g_status.store(primordial::client::DllStatus::failed, std::memory_order_release);
        return 1;
    }

    auto app = std::make_unique<primordial::client::Application>(module_param);
    if (app->initialize()) {
        g_app = std::move(app);
        g_status.store(primordial::client::DllStatus::ready, std::memory_order_release);
    } else {
        g_status.store(primordial::client::DllStatus::failed, std::memory_order_release);
    }

    FreeLibraryAndExitThread(worker_ref, 0);
}

} // namespace

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HANDLE thread = CreateThread(nullptr, 0, init_thread, module, 0, nullptr);
        if (!thread) {
            return FALSE;
        }
        CloseHandle(thread);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_status.store(primordial::client::DllStatus::stopping, std::memory_order_release);
        if (g_app) {
            g_app->shutdown(lpReserved != nullptr);
            g_app.reset();
        }
        g_status.store(primordial::client::DllStatus::stopped, std::memory_order_release);
    }
    return TRUE;
}
