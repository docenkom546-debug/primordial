#include "primordial/render/draw_list.hpp"
#include "primordial/render/menu_tab_icons_rgba.hpp"
#include "primordial/render/weapon_icons_rgba.hpp"

#pragma warning(push)
#pragma warning(disable : 4244)
#include <imgui.h>
#pragma warning(pop)
#include <algorithm>
#include <cmath>
#include <string>

namespace primordial::render {

Color4u8 color_lerp(Color4u8 a, Color4u8 b, float t) noexcept {
    if (t == 0.0f) return a;
    if (t == 1.0f) return b;
    return {
        static_cast<std::uint8_t>(static_cast<float>(b.r - a.r) * t + static_cast<float>(a.r)),
        static_cast<std::uint8_t>(static_cast<float>(b.g - a.g) * t + static_cast<float>(a.g)),
        static_cast<std::uint8_t>(static_cast<float>(b.b - a.b) * t + static_cast<float>(a.b)),
        static_cast<std::uint8_t>(static_cast<float>(a.a) * (1.0f - t) +
                                  static_cast<float>(b.a) * t + 0.5f),
    };
}

void DrawListWrapper::begin(ImDrawList* draw_list, ImFont* ui_font, ImFont* icon_font,
                            float alpha_scale, ImFont* header_font, void* logo_tex,
                            const void* const* icon_textures, ImFont* bold_font,
                            ImFont* small_font, const void* const* weapon_textures,
                            ImFont* hud_font) noexcept {
    dl_ = draw_list;
    ui_font_ = ui_font;
    icon_font_ = icon_font;
    header_font_ = header_font;
    bold_font_ = bold_font;
    small_font_ = small_font;
    hud_font_ = hud_font;
    logo_tex_ = logo_tex;
    icon_textures_ = icon_textures;
    weapon_textures_ = weapon_textures;
    alpha_scale_ = std::clamp(alpha_scale, 0.0f, 1.0f);
}

void DrawListWrapper::push_clip_rect(ui::Point2i pos, ui::Point2i size,
                                     bool intersect) const noexcept {
    if (!dl_) return;
    const ImVec2 min_p(static_cast<float>(pos.x), static_cast<float>(pos.y));
    const ImVec2 max_p(static_cast<float>(pos.x + std::max(0, size.x)),
                       static_cast<float>(pos.y + std::max(0, size.y)));
    dl_->PushClipRect(min_p, max_p, intersect);
}

void DrawListWrapper::pop_clip_rect() const noexcept {
    if (!dl_) return;
    dl_->PopClipRect();
}

void DrawListWrapper::add_filled_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                      float rounding, std::int32_t flags) const noexcept {
    if (!dl_) return;
    dl_->AddRectFilled(ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)),
                       ImVec2(static_cast<float>(pos.x + size.x),
                              static_cast<float>(pos.y + size.y)),
                       col.to_imgui_col32(alpha_scale_), rounding,
                       static_cast<ImDrawFlags>(flags));
}

void DrawListWrapper::add_filled_rounded_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                              float rounding) const noexcept {
    add_filled_rect(pos, size, col, rounding, ImDrawFlags_RoundCornersAll);
}

void DrawListWrapper::add_filled_top_rounded_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                                  float rounding) const noexcept {
    add_filled_rect(pos, size, col, rounding, ImDrawFlags_RoundCornersTop);
}

void DrawListWrapper::add_filled_bottom_rounded_rect(ui::Point2i pos, ui::Point2i size,
                                                     Color4u8 col, float rounding) const noexcept {
    add_filled_rect(pos, size, col, rounding, ImDrawFlags_RoundCornersBottom);
}

void DrawListWrapper::add_outlined_rect(ui::Point2i pos, ui::Point2i size, Color4u8 col,
                                        float rounding, std::int32_t flags) const noexcept {
    if (!dl_) return;
    dl_->AddRect(ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)),
                 ImVec2(static_cast<float>(pos.x + size.x),
                        static_cast<float>(pos.y + size.y)),
                 col.to_imgui_col32(alpha_scale_), rounding,
                 static_cast<ImDrawFlags>(flags), 1.0f);
}

void DrawListWrapper::add_gradient_rect(ui::Point2i pos, ui::Point2i size, Color4u8 c1, Color4u8 c2,
                                        bool horizontal, float rounding) const noexcept {
    if (!dl_) return;
    const ImVec2 min_p(static_cast<float>(pos.x), static_cast<float>(pos.y));
    const ImVec2 max_p(static_cast<float>(pos.x + size.x), static_cast<float>(pos.y + size.y));
    if (rounding <= 0.0f) {
        const ImU32 u1 = c1.to_imgui_col32(alpha_scale_);
        const ImU32 u2 = c2.to_imgui_col32(alpha_scale_);
        if (horizontal) {
            dl_->AddRectFilledMultiColor(min_p, max_p, u1, u2, u2, u1);
        } else {
            dl_->AddRectFilledMultiColor(min_p, max_p, u1, u1, u2, u2);
        }
        return;
    }

    const int vtx_start = dl_->VtxBuffer.Size;
    dl_->AddRectFilled(min_p, max_p, IM_COL32_WHITE, rounding, ImDrawFlags_RoundCornersAll);
    const int vtx_end = dl_->VtxBuffer.Size;
    const float span = std::max(1.0f, horizontal ? (max_p.x - min_p.x) : (max_p.y - min_p.y));
    for (int i = vtx_start; i < vtx_end; ++i) {
        auto& v = dl_->VtxBuffer[i];
        const float coord = horizontal ? (v.pos.x - min_p.x) : (v.pos.y - min_p.y);
        const float t = std::clamp(coord / span, 0.0f, 1.0f);
        const std::uint32_t orig_a = (v.col >> IM_COL32_A_SHIFT) & 0xFFu;
        Color4u8 shaded = color_lerp(c1, c2, t);
        shaded.a = static_cast<std::uint8_t>((static_cast<std::uint32_t>(shaded.a) * orig_a) / 255u);
        v.col = shaded.to_imgui_col32(alpha_scale_);
    }
}

void DrawListWrapper::add_circle_filled(ui::Point2i center, float radius, Color4u8 col,
                                        int segments) const noexcept {
    if (!dl_) return;
    dl_->AddCircleFilled(ImVec2(static_cast<float>(center.x), static_cast<float>(center.y)),
                         radius, col.to_imgui_col32(alpha_scale_), segments);
}

void DrawListWrapper::add_circle_outlined(ui::Point2i center, float radius, Color4u8 col,
                                          int segments, float thickness) const noexcept {
    if (!dl_) return;
    dl_->AddCircle(ImVec2(static_cast<float>(center.x), static_cast<float>(center.y)),
                   radius, col.to_imgui_col32(alpha_scale_), segments, thickness);
}

void DrawListWrapper::add_triangle_filled(ui::Point2i p1, ui::Point2i p2, ui::Point2i p3,
                                          Color4u8 col) const noexcept {
    if (!dl_) return;
    dl_->AddTriangleFilled(ImVec2(static_cast<float>(p1.x), static_cast<float>(p1.y)),
                           ImVec2(static_cast<float>(p2.x), static_cast<float>(p2.y)),
                           ImVec2(static_cast<float>(p3.x), static_cast<float>(p3.y)),
                           col.to_imgui_col32(alpha_scale_));
}

void DrawListWrapper::add_checkmark(ui::Point2i pos, float size, Color4u8 col) const noexcept {
    if (!dl_) return;
    const float thickness = std::fmaxf(1.0f, size / 5.0f);
    const float sz = size - thickness * 0.5f;
    const float pad = sz / 3.0f;
    const float x = static_cast<float>(pos.x) + thickness * 0.25f + pad;
    const float y = static_cast<float>(pos.y) + thickness * 0.25f + sz - pad * 0.5f;

    const ImVec2 pts[3] = {
        ImVec2(x - pad, y - pad),
        ImVec2(x, y),
        ImVec2(x + pad * 2.0f, y - pad * 2.0f),
    };
    dl_->AddPolyline(pts, 3, col.to_imgui_col32(alpha_scale_), ImDrawFlags_None, thickness);
}

// Reconstructed from sub_404768C0 (4-way layout reorder cross).
void DrawListWrapper::add_circle_filled_gradient(ui::Point2i center, float radius,
                                                 Color4u8 col_center, Color4u8 col_edge,
                                                 int segments) const noexcept {
    if (!dl_ || radius <= 0.5f || segments < 3) return;
    const ImU32 c_in = col_center.to_imgui_col32(alpha_scale_);
    const ImU32 c_out = col_edge.to_imgui_col32(alpha_scale_);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const float cx = static_cast<float>(center.x);
    const float cy = static_cast<float>(center.y);
    constexpr float kTwoPi = 6.28318530717958647692f;

    dl_->PrimReserve(segments * 3, segments + 2);
    const ImDrawIdx center_idx = static_cast<ImDrawIdx>(dl_->_VtxCurrentIdx);
    dl_->PrimVtx({cx, cy}, uv, c_in);
    for (int i = 0; i <= segments; ++i) {
        const float a = (static_cast<float>(i) / static_cast<float>(segments)) * kTwoPi;
        dl_->PrimVtx({cx + std::cos(a) * radius, cy + std::sin(a) * radius}, uv, c_out);
    }
    for (int i = 0; i < segments; ++i) {
        dl_->PrimWriteIdx(center_idx);
        dl_->PrimWriteIdx(static_cast<ImDrawIdx>(center_idx + 1 + i));
        dl_->PrimWriteIdx(static_cast<ImDrawIdx>(center_idx + 2 + i));
    }
}

void DrawListWrapper::add_reorder_cross(ui::Point2i center, Color4u8 col) const noexcept {
    if (!dl_) return;
    const std::int32_t cx = center.x;
    const std::int32_t cy = center.y;
    add_filled_rect({cx - 1, cy - 5}, {1, 5}, col);
    add_filled_rect({cx - 5, cy - 1}, {5, 1}, col);
    add_filled_rect({cx - 1, cy}, {1, 4}, col);
    add_filled_rect({cx, cy - 1}, {4, 1}, col);
    add_filled_rect({cx - 3, cy - 6}, {5, 1}, col);
    add_filled_rect({cx - 2, cy - 7}, {3, 1}, col);
    add_filled_rect({cx - 1, cy - 8}, {1, 1}, col);
    add_filled_rect({cx + 4, cy - 3}, {1, 5}, col);
    add_filled_rect({cx + 5, cy - 2}, {1, 3}, col);
    add_filled_rect({cx + 6, cy - 1}, {1, 1}, col);
    add_filled_rect({cx - 3, cy + 4}, {5, 1}, col);
    add_filled_rect({cx - 2, cy + 5}, {3, 1}, col);
    add_filled_rect({cx - 1, cy + 6}, {1, 1}, col);
    add_filled_rect({cx - 6, cy - 3}, {1, 5}, col);
    add_filled_rect({cx - 7, cy - 2}, {1, 3}, col);
    add_filled_rect({cx - 8, cy - 1}, {1, 1}, col);
}

ui::Point2i DrawListWrapper::calc_text_size_impl(ImFont* font,
                                                  std::string_view text) const noexcept {
    if (text.empty()) return {};
    const std::string buf(text);
    ImFont* f = font ? font : ImGui::GetFont();
    const ImVec2 sz = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.0f, buf.c_str());
    return {static_cast<std::int32_t>(std::ceil(sz.x)),
            static_cast<std::int32_t>(std::ceil(sz.y))};
}

ui::Point2i DrawListWrapper::calc_text_size(std::string_view text) const noexcept {
    return calc_text_size_impl(ui_font_, text);
}

ui::Point2i DrawListWrapper::calc_text_size_bold(std::string_view text) const noexcept {
    return calc_text_size_impl(bold_font_ ? bold_font_ : ui_font_, text);
}

ui::Point2i DrawListWrapper::calc_text_size_small(std::string_view text) const noexcept {
    return calc_text_size_impl(small_font_ ? small_font_ : ui_font_, text);
}

ui::Point2i DrawListWrapper::calc_text_size_hud(std::string_view text) const noexcept {
    ImFont* f = hud_font_ ? hud_font_ : (small_font_ ? small_font_ : ui_font_);
    return calc_text_size_impl(f, text);
}

void DrawListWrapper::draw_text_impl(ImFont* font, ui::Point2i pos, Color4u8 col,
                                     std::string_view text, TextAlign align,
                                     std::uint32_t flags) const noexcept {
    if (!dl_ || text.empty()) return;
    const std::string buf(text);
    ImFont* f = font ? font : ImGui::GetFont();
    const float font_size = f->FontSize;
    const ImVec2 text_sz = f->CalcTextSizeA(font_size, FLT_MAX, 0.0f, buf.c_str());

    float x = static_cast<float>(pos.x);
    float y = static_cast<float>(pos.y);

    switch (align) {
    case TextAlign::right:
        x -= text_sz.x;
        break;
    case TextAlign::center_x:
        x -= std::round(text_sz.x * 0.5f);
        break;
    case TextAlign::center_y:
        y -= std::round(text_sz.y * 0.5f);
        break;
    case TextAlign::right_center_y:
        x -= text_sz.x;
        y -= std::round(text_sz.y * 0.5f);
        break;
    case TextAlign::center:
        x -= std::round(text_sz.x * 0.5f);
        y -= std::round(text_sz.y * 0.5f);
        break;
    default:
        break;
    }

    const Color4u8 black{0, 0, 0, col.a};
    const ImU32 shadow_col = black.to_imgui_col32(alpha_scale_);
    if ((flags & text_dropshadow) != 0) {
        dl_->AddText(f, font_size, ImVec2(x + 1.0f, y + 1.0f), shadow_col, buf.c_str());
    } else if ((flags & text_outline) != 0) {
        dl_->AddText(f, font_size, ImVec2(x, y - 1.0f), shadow_col, buf.c_str());
        dl_->AddText(f, font_size, ImVec2(x + 1.0f, y), shadow_col, buf.c_str());
        dl_->AddText(f, font_size, ImVec2(x, y + 1.0f), shadow_col, buf.c_str());
        dl_->AddText(f, font_size, ImVec2(x - 1.0f, y), shadow_col, buf.c_str());
    }

    dl_->AddText(f, font_size, ImVec2(x, y), col.to_imgui_col32(alpha_scale_), buf.c_str());
}

void DrawListWrapper::add_text(ui::Point2i pos, Color4u8 col, std::string_view text,
                               TextAlign align, std::uint32_t flags) const noexcept {
    draw_text_impl(ui_font_, pos, col, text, align, flags);
}

void DrawListWrapper::add_text_bold(ui::Point2i pos, Color4u8 col, std::string_view text,
                                    TextAlign align, std::uint32_t flags) const noexcept {
    draw_text_impl(bold_font_ ? bold_font_ : ui_font_, pos, col, text, align, flags);
}

void DrawListWrapper::add_text_small(ui::Point2i pos, Color4u8 col, std::string_view text,
                                     TextAlign align, std::uint32_t flags) const noexcept {
    draw_text_impl(small_font_ ? small_font_ : ui_font_, pos, col, text, align, flags);
}

void DrawListWrapper::add_text_hud(ui::Point2i pos, Color4u8 col, std::string_view text,
                                   TextAlign align, std::uint32_t flags) const noexcept {
    ImFont* f = hud_font_ ? hud_font_ : (small_font_ ? small_font_ : ui_font_);
    draw_text_impl(f, pos, col, text, align, flags);
}

void DrawListWrapper::add_icon(ui::Point2i pos, Color4u8 col, std::string_view glyph,
                               TextAlign align) const noexcept {
    draw_text_impl(icon_font_ ? icon_font_ : ui_font_, pos, col, glyph, align, text_dropshadow);
}

void DrawListWrapper::add_header_text(ui::Point2i pos, Color4u8 col, std::string_view text,
                                      TextAlign align) const noexcept {
    draw_text_impl(header_font_ ? header_font_ : ui_font_, pos, col, text, align, text_dropshadow);
}

void DrawListWrapper::add_search_icon(ui::Point2i center, float radius, Color4u8 col) const noexcept {
    if (!dl_) return;
    const ImU32 c32 = col.to_imgui_col32(alpha_scale_);
    const ImVec2 c(static_cast<float>(center.x), static_cast<float>(center.y));
    dl_->AddCircle(c, radius, c32, 12, 1.3f);
    dl_->AddLine(ImVec2(c.x + radius * 0.7f, c.y + radius * 0.7f),
                 ImVec2(c.x + radius * 1.65f, c.y + radius * 1.65f), c32, 1.4f);
}

void DrawListWrapper::add_line(ui::Point2i p1, ui::Point2i p2, Color4u8 col,
                               float thickness) const noexcept {
    if (!dl_) return;
    dl_->AddLine(ImVec2(static_cast<float>(p1.x), static_cast<float>(p1.y)),
                 ImVec2(static_cast<float>(p2.x), static_cast<float>(p2.y)),
                 col.to_imgui_col32(alpha_scale_), thickness);
}

void DrawListWrapper::add_logo(ui::Point2i pos, ui::Point2i size) const noexcept {
    if (!dl_ || !logo_tex_) return;
    const auto col = Color4u8{255, 255, 255, 255}.to_imgui_col32(alpha_scale_);
    dl_->AddImage(reinterpret_cast<ImTextureID>(logo_tex_),
                  ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)),
                  ImVec2(static_cast<float>(pos.x + size.x), static_cast<float>(pos.y + size.y)),
                  ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), col);
}

ui::Point2i DrawListWrapper::menu_icon_size(MenuIconId icon_id) const noexcept {
    const auto idx = static_cast<std::size_t>(icon_id);
    if (idx >= kMenuTabIcons.size()) {
        return {0, 0};
    }
    return {static_cast<std::int32_t>(kMenuTabIcons[idx].width),
            static_cast<std::int32_t>(kMenuTabIcons[idx].height)};
}

void DrawListWrapper::add_menu_icon(ui::Point2i pos, Color4u8 col,
                                    MenuIconId icon_id) const noexcept {
    if (!dl_ || !icon_textures_) return;
    const auto idx = static_cast<std::size_t>(icon_id);
    if (idx >= kMenuTabIcons.size() || !icon_textures_[idx]) return;
    const auto& spec = kMenuTabIcons[idx];
    dl_->AddImage(reinterpret_cast<ImTextureID>(const_cast<void*>(icon_textures_[idx])),
                  ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)),
                  ImVec2(static_cast<float>(pos.x + static_cast<std::int32_t>(spec.width)),
                         static_cast<float>(pos.y + static_cast<std::int32_t>(spec.height))),
                  ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), col.to_imgui_col32(alpha_scale_));
}

ui::Point2i DrawListWrapper::weapon_icon_size(WeaponIconId icon_id,
                                              float target_h) const noexcept {
    const auto idx = static_cast<std::size_t>(icon_id);
    if (idx >= kWeaponIcons.size()) {
        return {0, 0};
    }
    const float w = static_cast<float>(kWeaponIcons[idx].width);
    const float h = static_cast<float>(kWeaponIcons[idx].height);
    if (target_h > 1.0f && h > 0.0f) {
        const float scale = target_h / h;
        return {static_cast<std::int32_t>(std::round(w * scale)),
                static_cast<std::int32_t>(std::round(target_h))};
    }
    return {static_cast<std::int32_t>(kWeaponIcons[idx].width),
            static_cast<std::int32_t>(kWeaponIcons[idx].height)};
}

void DrawListWrapper::add_weapon_icon(ui::Point2i pos, Color4u8 col, WeaponIconId icon_id,
                                      float target_h) const noexcept {
    if (!dl_ || !weapon_textures_) return;
    const auto idx = static_cast<std::size_t>(icon_id);
    if (idx >= kWeaponIcons.size() || !weapon_textures_[idx]) return;
    const ui::Point2i sz = weapon_icon_size(icon_id, target_h);
    dl_->AddImage(reinterpret_cast<ImTextureID>(const_cast<void*>(weapon_textures_[idx])),
                  ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)),
                  ImVec2(static_cast<float>(pos.x + sz.x), static_cast<float>(pos.y + sz.y)),
                  ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), col.to_imgui_col32(alpha_scale_));
}

} // namespace primordial::render
