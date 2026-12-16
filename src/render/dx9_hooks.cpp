#include "primordial/render/dx9_hooks.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/interfaces.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/pattern_scan.hpp"
#include "primordial/engine/player.hpp"
#include "primordial/render/draw_list.hpp"
#include "primordial/render/fog_screamer_rgba.hpp"
#include "primordial/render/menu_icons_font.hpp"
#include "primordial/render/menu_logo_rgba.hpp"
#include "primordial/render/menu_tab_icons_rgba.hpp"
#include "primordial/render/roboto_fonts_ttf.hpp"
#include "primordial/render/smallest_pixel_ttf.hpp"
#include "primordial/render/weapon_icons_rgba.hpp"
#include "primordial/ui/input.hpp"
#include "primordial/ui/menu_bootstrap.hpp"
#include "primordial/visuals/visuals.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

#include <d3d9.h>
#pragma warning(push)
#pragma warning(disable : 4244)
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#pragma warning(pop)
#include <atomic>
#include <cstdint>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam,
                                                             LPARAM lParam);

namespace font {
ImFont* tab = nullptr;
} // namespace font

namespace primordial::render {

namespace {

using PresentFn = long(__stdcall*)(void* device, const void* src_rect, const void* dst_rect,
                                   HWND dst_window, const void* dirty_region);
using ResetFn = long(__stdcall*)(void* device, void* present_params);

PresentFn g_orig_present = nullptr;
ResetFn g_orig_reset = nullptr;
HWND g_game_window = nullptr;
WNDPROC g_orig_wndproc = nullptr;
std::atomic<bool> g_imgui_ready{false};
std::atomic<float> g_wheel_delta{0.0f};
ImFont* g_ui_font = nullptr;
ImFont* g_icon_font = nullptr;
ImFont* g_header_font = nullptr;
ImFont* g_bold_font = nullptr;
ImFont* g_small_font = nullptr;
ImFont* g_esp_name_font = nullptr;
ImFont* g_esp_small_font = nullptr;
IDirect3DTexture9* g_logo_texture = nullptr;
std::uint32_t g_logo_accent_abgr = 0;
IDirect3DTexture9* g_fog_screamer_texture = nullptr;
std::array<IDirect3DTexture9*, static_cast<std::size_t>(MenuIconId::count)> g_menu_icon_textures{};
std::array<const void*, static_cast<std::size_t>(MenuIconId::count)> g_menu_icon_ptrs{};
std::array<IDirect3DTexture9*, static_cast<std::size_t>(WeaponIconId::count)>
    g_weapon_icon_textures{};
std::array<const void*, static_cast<std::size_t>(WeaponIconId::count)> g_weapon_icon_ptrs{};

void ensure_logo_texture(IDirect3DDevice9* device) noexcept {
    if (!device) {
        return;
    }
    const Color4u8 accent = ui::accent_color();
    const std::uint32_t packed = accent.to_imgui_col32();
    if (g_logo_texture && g_logo_accent_abgr == packed) {
        return;
    }
    if (!g_logo_texture) {
        if (FAILED(device->CreateTexture(kLogoWidth, kLogoHeight, 1, D3DUSAGE_DYNAMIC,
                                         D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_logo_texture,
                                         nullptr)) ||
            !g_logo_texture) {
            return;
        }
    }
    D3DLOCKED_RECT locked{};
    if (FAILED(g_logo_texture->LockRect(0, &locked, nullptr, D3DLOCK_DISCARD))) {
        return;
    }
    auto* dst_rows = static_cast<std::uint8_t*>(locked.pBits);
    for (int y = 0; y < kLogoHeight; ++y) {
        auto* dst = dst_rows + y * locked.Pitch;
        for (int x = 0; x < kLogoWidth; ++x) {
            const std::size_t idx = static_cast<std::size_t>((y * kLogoWidth + x) * 4);
            std::uint8_t r = kPrimordialLogoRgba[idx + 0];
            std::uint8_t g = kPrimordialLogoRgba[idx + 1];
            std::uint8_t b = kPrimordialLogoRgba[idx + 2];
            const std::uint8_t a = kPrimordialLogoRgba[idx + 3];
            // Exact sand/text recolor from 0x404617ab..0x40461853: r - g > 10 && r - b > 10.
            if (static_cast<int>(r) - static_cast<int>(g) > 10 &&
                static_cast<int>(r) - static_cast<int>(b) > 10) {
                r = accent.r;
                g = accent.g;
                b = accent.b;
            }
            dst[x * 4 + 0] = b;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = r;
            dst[x * 4 + 3] = a;
        }
    }
    g_logo_texture->UnlockRect(0);
    g_logo_accent_abgr = packed;
}

template <typename SpecArray, typename TexArray, typename PtrArray>
void upload_rgba_icon_array(IDirect3DDevice9* device, const SpecArray& specs, TexArray& textures,
                            PtrArray& ptrs) noexcept {
    if (!device) {
        return;
    }
    for (std::size_t i = 0; i < specs.size(); ++i) {
        if (textures[i]) {
            continue;
        }
        const auto& spec = specs[i];
        if (FAILED(device->CreateTexture(spec.width, spec.height, 1, D3DUSAGE_DYNAMIC,
                                         D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &textures[i],
                                         nullptr)) ||
            !textures[i]) {
            continue;
        }
        D3DLOCKED_RECT locked{};
        if (FAILED(textures[i]->LockRect(0, &locked, nullptr, D3DLOCK_DISCARD))) {
            textures[i]->Release();
            textures[i] = nullptr;
            continue;
        }
        auto* dst_rows = static_cast<std::uint8_t*>(locked.pBits);
        for (std::uint32_t y = 0; y < spec.height; ++y) {
            auto* dst = dst_rows + y * locked.Pitch;
            for (std::uint32_t x = 0; x < spec.width; ++x) {
                const std::size_t idx = static_cast<std::size_t>((y * spec.width + x) * 4);
                dst[x * 4 + 0] = spec.rgba[idx + 2];
                dst[x * 4 + 1] = spec.rgba[idx + 1];
                dst[x * 4 + 2] = spec.rgba[idx + 0];
                dst[x * 4 + 3] = spec.rgba[idx + 3];
            }
        }
        textures[i]->UnlockRect(0);
        ptrs[i] = textures[i];
    }
}

template <typename TexArray, typename PtrArray>
void release_icon_array(TexArray& textures, PtrArray& ptrs) noexcept {
    for (std::size_t i = 0; i < textures.size(); ++i) {
        if (textures[i]) {
            textures[i]->Release();
            textures[i] = nullptr;
        }
        ptrs[i] = nullptr;
    }
}

void ensure_fog_screamer_texture(IDirect3DDevice9* device) noexcept {
    if (!device || g_fog_screamer_texture) {
        return;
    }
    if (FAILED(device->CreateTexture(kFogScreamerWidth, kFogScreamerHeight, 1, D3DUSAGE_DYNAMIC,
                                     D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_fog_screamer_texture,
                                     nullptr)) ||
        !g_fog_screamer_texture) {
        return;
    }
    D3DLOCKED_RECT locked{};
    if (FAILED(g_fog_screamer_texture->LockRect(0, &locked, nullptr, D3DLOCK_DISCARD))) {
        g_fog_screamer_texture->Release();
        g_fog_screamer_texture = nullptr;
        return;
    }
    auto* dst_rows = static_cast<std::uint8_t*>(locked.pBits);
    for (int y = 0; y < kFogScreamerHeight; ++y) {
        auto* dst = dst_rows + y * locked.Pitch;
        for (int x = 0; x < kFogScreamerWidth; ++x) {
            const std::size_t idx = static_cast<std::size_t>((y * kFogScreamerWidth + x) * 4);
            dst[x * 4 + 0] = kFogScreamerRgba[idx + 2];
            dst[x * 4 + 1] = kFogScreamerRgba[idx + 1];
            dst[x * 4 + 2] = kFogScreamerRgba[idx + 0];
            dst[x * 4 + 3] = kFogScreamerRgba[idx + 3];
        }
    }
    g_fog_screamer_texture->UnlockRect(0);
}

void ensure_menu_icon_textures(IDirect3DDevice9* device) noexcept {
    upload_rgba_icon_array(device, kMenuTabIcons, g_menu_icon_textures, g_menu_icon_ptrs);
    upload_rgba_icon_array(device, kWeaponIcons, g_weapon_icon_textures, g_weapon_icon_ptrs);
}

void release_menu_textures() noexcept {
    if (g_logo_texture) {
        g_logo_texture->Release();
        g_logo_texture = nullptr;
        g_logo_accent_abgr = 0;
    }
    if (g_fog_screamer_texture) {
        g_fog_screamer_texture->Release();
        g_fog_screamer_texture = nullptr;
    }
    release_icon_array(g_menu_icon_textures, g_menu_icon_ptrs);
    release_icon_array(g_weapon_icon_textures, g_weapon_icon_ptrs);
}

constexpr std::int32_t kButtonMouseLeft = 107;
constexpr std::int32_t kButtonMouseRight = 108;
constexpr std::int32_t kButtonMouseMiddle = 109;
constexpr std::int32_t kButtonMouseX1 = 110;
constexpr std::int32_t kButtonMouseX2 = 111;

[[nodiscard]] std::int32_t vk_to_button_code(WPARAM wparam, LPARAM lparam) noexcept {
    if (wparam >= '0' && wparam <= '9') {
        return 1 + static_cast<std::int32_t>(wparam - '0');
    }
    if (wparam >= 'A' && wparam <= 'Z') {
        return 11 + static_cast<std::int32_t>(wparam - 'A');
    }
    if (wparam >= VK_NUMPAD0 && wparam <= VK_NUMPAD9) {
        return 37 + static_cast<std::int32_t>(wparam - VK_NUMPAD0);
    }
    if (wparam >= VK_F1 && wparam <= VK_F12) {
        return 92 + static_cast<std::int32_t>(wparam - VK_F1);
    }

    const bool extended = (lparam & (1 << 24)) != 0;
    const UINT scancode = static_cast<UINT>((lparam >> 16) & 0xFFu);
    switch (wparam) {
    case VK_DIVIDE:
        return 47;
    case VK_MULTIPLY:
        return 48;
    case VK_SUBTRACT:
        return 49;
    case VK_ADD:
        return 50;
    case VK_DECIMAL:
        return 52;
    case VK_OEM_4:
        return 53;
    case VK_OEM_6:
        return 54;
    case VK_OEM_1:
        return 55;
    case VK_OEM_7:
        return 56;
    case VK_OEM_3:
        return 57;
    case VK_OEM_COMMA:
        return 58;
    case VK_OEM_PERIOD:
        return 59;
    case VK_OEM_2:
        return 60;
    case VK_OEM_5:
        return 61;
    case VK_OEM_MINUS:
        return 62;
    case VK_OEM_PLUS:
        return 63;
    case VK_RETURN:
        return extended ? 51 : 64;
    case VK_SPACE:
        return 65;
    case VK_BACK:
        return 66;
    case VK_TAB:
        return 67;
    case VK_CAPITAL:
        return 68;
    case VK_NUMLOCK:
        return 69;
    case VK_ESCAPE:
        return 70;
    case VK_SCROLL:
        return 71;
    case VK_INSERT:
        return 72;
    case VK_DELETE:
        return 73;
    case VK_HOME:
        return 74;
    case VK_END:
        return 75;
    case VK_PRIOR:
        return 76;
    case VK_NEXT:
        return 77;
    case VK_PAUSE:
        return 78;
    case VK_MENU:
        return extended ? 80 : 79;
    case VK_CONTROL:
        return extended ? 82 : 81;
    case VK_SHIFT:
        return (MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT) ? 84 : 83;
    case VK_LWIN:
        return 85;
    case VK_RWIN:
        return 86;
    case VK_APPS:
        return 87;
    case VK_UP:
        return 88;
    case VK_LEFT:
        return 89;
    case VK_DOWN:
        return 90;
    case VK_RIGHT:
        return 91;
    default:
        return 0;
    }
}

std::atomic<int> g_menu_cursor{static_cast<int>(ui::CursorType::arrow)};

void apply_win32_cursor(ui::CursorType cursor) noexcept {
    LPCSTR idc = IDC_ARROW;
    switch (cursor) {
    case ui::CursorType::text:
        idc = IDC_IBEAM;
        break;
    case ui::CursorType::resize_nwse:
        idc = IDC_SIZENWSE;
        break;
    case ui::CursorType::hand:
        idc = IDC_HAND;
        break;
    case ui::CursorType::reorder:
        idc = IDC_SIZEALL;
        break;
    default:
        idc = IDC_ARROW;
        break;
    }
    const HCURSOR target = LoadCursorA(nullptr, idc);
    if (target && GetCursor() != target) {
        SetCursor(target);
    }
}

LRESULT __stdcall hk_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto& input = ui::get_input_state();
    auto& window = ui::get_menu_window();

    if (msg == WM_KEYDOWN && wparam == VK_INSERT && (lparam & (1 << 30)) == 0) {
        const bool next_open = !window.is_open();
        window.set_open(next_open);
        if (!next_open && GetCapture() == hwnd) {
            ReleaseCapture();
        }
        return TRUE;
    }

    if (msg == WM_KILLFOCUS) {
        input.reset_keys();
    } else if (msg == WM_MOUSEMOVE) {
        input.set_mouse_pos({static_cast<std::int32_t>(static_cast<short>(LOWORD(lparam))),
                             static_cast<std::int32_t>(static_cast<short>(HIWORD(lparam)))});
    } else if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) {
        input.set_mouse_pos({static_cast<std::int32_t>(static_cast<short>(LOWORD(lparam))),
                             static_cast<std::int32_t>(static_cast<short>(HIWORD(lparam)))});
        input.set_key_state(kButtonMouseLeft, 1);
    } else if (msg == WM_LBUTTONUP) {
        input.set_key_state(kButtonMouseLeft, 0);
    } else if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK) {
        input.set_mouse_pos({static_cast<std::int32_t>(static_cast<short>(LOWORD(lparam))),
                             static_cast<std::int32_t>(static_cast<short>(HIWORD(lparam)))});
        input.set_key_state(kButtonMouseRight, 1);
    } else if (msg == WM_RBUTTONUP) {
        input.set_key_state(kButtonMouseRight, 0);
    } else if (msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK) {
        input.set_key_state(kButtonMouseMiddle, 1);
    } else if (msg == WM_MBUTTONUP) {
        input.set_key_state(kButtonMouseMiddle, 0);
    } else if (msg == WM_XBUTTONDOWN || msg == WM_XBUTTONDBLCLK) {
        const WORD btn = GET_XBUTTON_WPARAM(wparam);
        input.set_key_state(btn == XBUTTON1 ? kButtonMouseX1 : kButtonMouseX2, 1);
    } else if (msg == WM_XBUTTONUP) {
        const WORD btn = GET_XBUTTON_WPARAM(wparam);
        input.set_key_state(btn == XBUTTON1 ? kButtonMouseX1 : kButtonMouseX2, 0);
    } else if (msg == WM_SYSKEYDOWN || msg == WM_KEYDOWN) {
        if (const std::int32_t code = vk_to_button_code(wparam, lparam); code != 0) {
            const bool repeat = (lparam & (1 << 30)) != 0;
            input.set_key_state(code, repeat ? 2 : 1);
        }
    } else if (msg == WM_SYSKEYUP || msg == WM_KEYUP) {
        if (const std::int32_t code = vk_to_button_code(wparam, lparam); code != 0) {
            input.set_key_state(code, 0);
        }
    } else if (msg == WM_MOUSEWHEEL) {
        g_wheel_delta.store(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / 120.0f,
                            std::memory_order_relaxed);
    }

    if (g_imgui_ready.load(std::memory_order_acquire) && window.is_open()) {
        if (msg == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT) {
            apply_win32_cursor(
                static_cast<ui::CursorType>(g_menu_cursor.load(std::memory_order_acquire)));
            return TRUE;
        }
        ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam);
        if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) {
            return TRUE;
        }
        if (input.is_capturing_keyboard() &&
            (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP ||
             msg == WM_CHAR)) {
            return TRUE;
        }
    }

    return CallWindowProcA(g_orig_wndproc, hwnd, msg, wparam, lparam);
}

void ensure_imgui_initialized(IDirect3DDevice9* device) noexcept {
    if (g_imgui_ready.load(std::memory_order_acquire) || !device || !g_game_window) {
        return;
    }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    ImFontConfig ui_cfg{};
    ui_cfg.FontDataOwnedByAtlas = false;
    ui_cfg.OversampleH = 3;
    ui_cfg.OversampleV = 1;
    ui_cfg.PixelSnapH = true;

    // FreeType measures SizePixels in EM pixels; stb_truetype scales by
    // (hhea.ascent - hhea.descent) / unitsPerEm = 2701 / 2048 (~1.31885x) for Roboto.
    g_ui_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kRobotoRegularTtf.data()),
        static_cast<int>(kRobotoRegularTtf.size()), 16.5f, &ui_cfg);
    if (!g_ui_font) {
        g_ui_font = io.Fonts->AddFontDefault();
    }

    ImFontConfig icon_cfg{};
    icon_cfg.FontDataOwnedByAtlas = false;
    g_icon_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kMenuIconsFontTtf.data()),
        static_cast<int>(kMenuIconsFontTtf.size()), 22.0f, &icon_cfg);

    g_header_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kRobotoRegularTtf.data()),
        static_cast<int>(kRobotoRegularTtf.size()), 17.5f, &ui_cfg);
    if (!g_header_font) {
        g_header_font = g_ui_font;
    }

    g_bold_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kRobotoMediumTtf.data()),
        static_cast<int>(kRobotoMediumTtf.size()), 17.0f, &ui_cfg);
    if (!g_bold_font) {
        g_bold_font = g_ui_font;
    }

    g_small_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kRobotoRegularTtf.data()),
        static_cast<int>(kRobotoRegularTtf.size()), 14.5f, &ui_cfg);
    if (!g_small_font) {
        g_small_font = g_ui_font;
    }

    // Dedicated crisp ESP fonts matching original Primordial (Verdana 12px for Names, Smallest Pixel-7 10px for Flags/HP)
    ImFontConfig esp_cfg{};
    esp_cfg.OversampleH = 1;
    esp_cfg.OversampleV = 1;
    esp_cfg.PixelSnapH = true;
    const ImWchar* esp_ranges = io.Fonts->GetGlyphRangesCyrillic();
    g_esp_name_font =
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdana.ttf", 12.0f, &esp_cfg, esp_ranges);
    if (!g_esp_name_font) {
        g_esp_name_font = io.Fonts->AddFontFromMemoryTTF(
            const_cast<std::uint8_t*>(kRobotoRegularTtf.data()),
            static_cast<int>(kRobotoRegularTtf.size()), 12.0f, &ui_cfg);
    }

    ImFontConfig pixel_cfg = esp_cfg;
    pixel_cfg.FontDataOwnedByAtlas = false;
    g_esp_small_font = io.Fonts->AddFontFromMemoryTTF(
        const_cast<std::uint8_t*>(kSmallestPixelTtf.data()),
        static_cast<int>(kSmallestPixelTtf.size()), 10.0f, &pixel_cfg,
        io.Fonts->GetGlyphRangesDefault());
    if (!g_esp_small_font) {
        g_esp_small_font = io.Fonts->AddFontFromFileTTF(
            "C:\\Windows\\Fonts\\tahoma.ttf", 10.0f, &esp_cfg, esp_ranges);
    }
    if (!g_esp_small_font) {
        g_esp_small_font = io.Fonts->AddFontFromMemoryTTF(
            const_cast<std::uint8_t*>(kRobotoRegularTtf.data()),
            static_cast<int>(kRobotoRegularTtf.size()), 10.0f, &ui_cfg);
    }

    font::tab = g_ui_font;

    ImGui_ImplWin32_Init(g_game_window);
    ImGui_ImplDX9_Init(device);

    RECT rc{};
    GetClientRect(g_game_window, &rc);
    ui::ensure_menu_initialized(rc.right - rc.left, rc.bottom - rc.top);

    g_imgui_ready.store(true, std::memory_order_release);
}

long __stdcall hk_present(void* device_ptr, const void* src_rect, const void* dst_rect,
                          HWND dst_window, const void* dirty_region) {
    auto* device = static_cast<IDirect3DDevice9*>(device_ptr);
    if (device) {
        ensure_imgui_initialized(device);
        if (g_imgui_ready.load(std::memory_order_acquire)) {
            ImGuiIO& io = ImGui::GetIO();
            io.MouseDrawCursor = false;
            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

            // Exact sequence from 0x402206ff..0x4022072c:
            ImGui_ImplDX9_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            ensure_logo_texture(device);
            ensure_menu_icon_textures(device);

            DrawListWrapper dl;
            dl.begin(ImGui::GetBackgroundDrawList(), g_ui_font, g_icon_font, 1.0f,
                     g_header_font, g_logo_texture, g_menu_icon_ptrs.data(),
                     g_bold_font, g_small_font, g_weapon_icon_ptrs.data());
            auto& input = ui::get_input_state();
            static bool s_prev_pick_lmb = false;
            const bool pick_lmb_down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            const bool pick_lmb_pressed = pick_lmb_down && !s_prev_pick_lmb;
            s_prev_pick_lmb = pick_lmb_down;
            if (input.picking_color_owner() != nullptr && g_game_window && pick_lmb_pressed) {
                POINT pt{input.mouse_pos().x, input.mouse_pos().y};
                ClientToScreen(g_game_window, &pt);
                if (HDC hdc = GetDC(nullptr)) {
                    const COLORREF col = GetPixel(hdc, pt.x, pt.y);
                    ReleaseDC(nullptr, hdc);
                    if (col != CLR_INVALID) {
                        input.deliver_picked_color(GetRValue(col), GetGValue(col), GetBValue(col));
                    } else {
                        input.cancel_color_pick();
                    }
                } else {
                    input.cancel_color_pick();
                }
            }
            DrawListWrapper esp_dl;
            esp_dl.begin(ImGui::GetBackgroundDrawList(),
                         g_esp_name_font ? g_esp_name_font : g_ui_font, g_icon_font, 1.0f,
                         g_header_font, g_logo_texture, g_menu_icon_ptrs.data(),
                         g_esp_name_font ? g_esp_name_font : g_bold_font,
                         g_esp_small_font ? g_esp_small_font : g_small_font,
                         g_weapon_icon_ptrs.data(), g_small_font);
            visuals::render_esp(esp_dl, static_cast<std::int32_t>(io.DisplaySize.x),
                                static_cast<std::int32_t>(io.DisplaySize.y));
            visuals::update_spectators();
            const float dt = io.DeltaTime > 0.0f ? io.DeltaTime : (1.0f / 60.0f);
            const float wheel = g_wheel_delta.exchange(0.0f, std::memory_order_relaxed);
            ui::render_menu(dl, dt, wheel);

            static bool s_fog_inited = false;
            static bool s_prev_fog = false;
            static float s_fog_screamer_timer = 0.0f;
            const bool cur_fog = ui::cfg_bool("k451");
            if (!s_fog_inited) {
                s_prev_fog = cur_fog;
                s_fog_inited = true;
            } else if (cur_fog && !s_prev_fog) {
                s_fog_screamer_timer = 0.5f;
            }
            s_prev_fog = cur_fog;
            if (s_fog_screamer_timer > 0.0f) {
                ensure_fog_screamer_texture(device);
                if (g_fog_screamer_texture) {
                    if (ImDrawList* fg = ImGui::GetForegroundDrawList()) {
                        fg->AddImage(reinterpret_cast<ImTextureID>(g_fog_screamer_texture),
                                     ImVec2(0.0f, 0.0f), io.DisplaySize);
                    }
                }
                s_fog_screamer_timer = (std::max)(0.0f, s_fog_screamer_timer - dt);
            }

            if (ui::get_menu_window().is_open()) {
                const ui::CursorType desired_cursor = input.cursor();
                g_menu_cursor.store(static_cast<int>(desired_cursor), std::memory_order_release);
                apply_win32_cursor(desired_cursor);
            }

            // Poll all toggle keybinds every frame (even when menu is closed or on another tab)
            ui::poll_all_keybinds();

            // Clear pressed transition state after UI frame
            input.end_frame();
            if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
                input.set_key_state(kButtonMouseLeft, 0);
            }
            if ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) == 0) {
                input.set_key_state(kButtonMouseRight, 0);
            }

            ImGui::EndFrame();
            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        }
    }
    return g_orig_present(device_ptr, src_rect, dst_rect, dst_window, dirty_region);
}

long __stdcall hk_reset(void* device, void* present_params) {
    release_menu_textures();
    if (g_imgui_ready.load(std::memory_order_acquire)) {
        ImGui_ImplDX9_InvalidateDeviceObjects();
    }
    const long hr = g_orig_reset(device, present_params);
    if (SUCCEEDED(hr) && g_imgui_ready.load(std::memory_order_acquire)) {
        ImGui_ImplDX9_CreateDeviceObjects();
    }
    return hr;
}

void* resolve_dx9_device() noexcept {
    const std::uintptr_t addr =
        engine::find_pattern("shaderapidx9.dll", "A1 ? ? ? ? 50 8B 08 FF 51 0C");
    if (!addr) {
        return nullptr;
    }
    void** device_ptr = *reinterpret_cast<void***>(addr + 1);
    return device_ptr ? *device_ptr : nullptr;
}

} // namespace

bool install_dx9_hooks(engine::HookManager& hooks) noexcept {
    void* device = resolve_dx9_device();
    if (!device) {
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(device);
    if (!vtable) {
        return false;
    }

    g_game_window = FindWindowA("Valve001", nullptr);
    if (g_game_window) {
        g_orig_wndproc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(
            g_game_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hk_wndproc)));
    }

    if (!hooks.add_hook("IDirect3DDevice9::Reset", vtable[16], reinterpret_cast<void*>(&hk_reset),
                        reinterpret_cast<void**>(&g_orig_reset))) {
        return false;
    }
    if (!hooks.add_hook("IDirect3DDevice9::Present", vtable[17],
                        reinterpret_cast<void*>(&hk_present),
                        reinterpret_cast<void**>(&g_orig_present))) {
        return false;
    }

    return true;
}

void uninstall_dx9_hooks() noexcept {
    if (g_game_window && g_orig_wndproc) {
        SetWindowLongPtrA(g_game_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_wndproc));
        g_orig_wndproc = nullptr;
        g_game_window = nullptr;
    }
    release_menu_textures();
    if (g_imgui_ready.exchange(false, std::memory_order_acq_rel)) {
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
}

bool is_menu_open() noexcept {
    return ui::get_menu_window().is_open();
}

} // namespace primordial::render
