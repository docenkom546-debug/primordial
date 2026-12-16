cmake_minimum_required(VERSION 3.21)
project(primordial_reconstructed LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "primordial_reconstructed requires a Windows x86 (32-bit) toolchain.")
endif()

add_library(minhook STATIC
  third_party/minhook/src/buffer.c
  third_party/minhook/src/hook.c
  third_party/minhook/src/trampoline.c
  third_party/minhook/src/hde/hde32.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)

add_library(imgui STATIC
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
  third_party/imgui/backends/imgui_impl_dx9.cpp
  third_party/imgui/backends/imgui_impl_win32.cpp
)
target_include_directories(imgui PUBLIC third_party/imgui third_party/imgui/backends)

add_library(primordial_core STATIC
  src/animation/animation.cpp
  src/client/application.cpp
  src/engine/client_hooks.cpp
  src/engine/exploits.cpp
  src/engine/cvar.cpp
  src/engine/entity_list.cpp
  src/engine/hooks.cpp
  src/engine/interfaces.cpp
  src/engine/netvars.cpp
  src/engine/pattern_scan.cpp
  src/engine/prediction.cpp
  src/engine/trace.cpp
  src/lagcomp/lagcomp.cpp
  src/misc/utility.cpp
  src/movement/movement.cpp
  src/rage/aimbot.cpp
  src/rage/anti_aim.cpp
  src/rage/autowall.cpp
  src/rage/hitchance.cpp
  src/rage/hitscan.cpp
  src/render/draw_list.cpp
  src/render/dx9_hooks.cpp
  src/resolver/resolver.cpp
  src/ui/checkbox.cpp
  src/ui/color_textbox_widgets.cpp
  src/ui/extra_widgets.cpp
  src/ui/groupbox.cpp
  src/ui/input.cpp
  src/ui/menu_bootstrap.cpp
  src/ui/menu_subtab.cpp
  src/ui/menu_window.cpp
  src/ui/primordial_config.cpp
  src/ui/widgets.cpp
  src/visuals/visuals.cpp
)
target_include_directories(primordial_core PUBLIC include)
target_link_libraries(primordial_core PUBLIC minhook imgui)
target_compile_features(primordial_core PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(primordial_core PRIVATE /W4 /WX /fp:precise)
endif()

add_library(primordial_client SHARED
  src/client/dll_main.cpp
)
target_link_libraries(primordial_client PRIVATE primordial_core user32 gdi32 d3d9)
target_compile_definitions(primordial_client PRIVATE PRIMORDIAL_DLL_BUILD)
set_target_properties(primordial_client PROPERTIES OUTPUT_NAME "primordial_client")
