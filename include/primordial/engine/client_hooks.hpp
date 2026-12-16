#pragma once

#include "primordial/engine/cvar.hpp"
#include "primordial/engine/entity_list.hpp"
#include "primordial/engine/hooks.hpp"
#include "primordial/engine/netvars.hpp"
#include "primordial/engine/prediction.hpp"
#include "primordial/engine/trace.hpp"

namespace primordial::engine {

bool install_client_hooks(HookManager& hooks) noexcept;
void shutdown_client_hooks() noexcept;

[[nodiscard]] const EngineClient& get_engine() noexcept;
[[nodiscard]] const NetvarManager& get_netvars() noexcept;
[[nodiscard]] const CvarManager& get_cvars() noexcept;
[[nodiscard]] const EnginePrediction& get_prediction() noexcept;
[[nodiscard]] const EngineTrace& get_trace() noexcept;

} // namespace primordial::engine
