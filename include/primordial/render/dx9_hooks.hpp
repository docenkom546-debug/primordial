#pragma once

#include "primordial/engine/hooks.hpp"

namespace primordial::render {

bool install_dx9_hooks(engine::HookManager& hooks) noexcept;
void uninstall_dx9_hooks() noexcept;
bool is_menu_open() noexcept;

} // namespace primordial::render
