#pragma once

#include "primordial/core/types.hpp"
#include "primordial/render/draw_list.hpp"

#include <cstdint>

namespace primordial::visuals {

using DrawModelExecuteFn = void(__thiscall*)(void* ecx, void* ctx, const void* state,
                                             const void* info, void* bone_to_world);

struct BacktrackBoneRecord {
    const core::Matrix3x4* bones{nullptr};
    std::int32_t count{0};
};
using BacktrackQueryFn = bool (*)(std::int32_t player_index,
                                  BacktrackBoneRecord& out_record) noexcept;

void set_backtrack_query(BacktrackQueryFn fn) noexcept;

void initialize(void* base_client) noexcept;
void shutdown() noexcept;

void render_esp(render::DrawListWrapper& dl, std::int32_t screen_w, std::int32_t screen_h) noexcept;
void apply_frame_stage(int stage) noexcept;
void apply_frame_stage_post(int stage) noexcept;
void on_override_view_pre() noexcept;
void on_override_view(void* view_setup) noexcept;
[[nodiscard]] float on_get_viewmodel_fov(float base_fov) noexcept;
[[nodiscard]] bool on_do_post_screen_space_effects() noexcept;
void on_do_post_screen_space_effects_post(bool restore_scoped) noexcept;
void on_fire_event_client_side(void* game_event) noexcept;
void update_spectators() noexcept;
[[nodiscard]] bool should_skip_panel(const char* panel_name) noexcept;

bool on_draw_model_execute(void* model_render, void* ctx, const void* state, const void* info,
                           void* bone_to_world, DrawModelExecuteFn orig_fn) noexcept;

} // namespace primordial::visuals
