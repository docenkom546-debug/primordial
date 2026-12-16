# Primordial CS:GO Reconstruction Notes

## Binary Ground Truth (`primordial.bin`)
- **Architecture**: Windows x86 (32-bit), MSVC C++20 target.
- **Native ImageBase**: `0x40000000` (raw dump size `18,976,768` bytes = `0x1219000`).
- **EntryPoint RVA**: `0x52F64E` (`EntryPoint` -> `sub_52FCEB` + `sub_52F518`).
- **Current IDB state**: Loaded as flat `seg000` at `0x0..0x1219000` (`---`). Needs rebase to `0x40000000` and section split (`.text`, `.rdata`, `.data`) for full xrefs/RTTI.

## Key Hubs Observed
- `0x4647F0` (`sub_4647F0(uint32_t id)`): FNV-1a (`0x811C9DC5`, `16777619`) lookup into registry/config table (`sub_14E8C0`), returns `*(entry + 12)`.
- `0x17EA80` (`sub_17EA80`): Local player/entity lookup via engine/client interface globals (`0x4079E4B0`, `0x4097CC3C`).
- **sol2 CTTI Type Anchors**:
  - `features::rage::aimbot::{lua_hit_t, lua_miss_t, lua_shot_t}`
  - `features::rage::anti_aim::lua_context_t`
  - `features::rage::hitscan::lua_context_t`
  - `features::rage::target_selection::lua_context_t`
  - `features::visuals::esp::models::lua_model_context_t`
  - `features::visuals::esp::players::lua_context_t`
  - `lua::wrappers::lua_entity_list::lua_entity_t`

## External Loader Reference (`primordial-csgo`)
- `Hooks.hpp`: 71 hook detours (`client.dll`, `engine.dll`, `materialsystem.dll`, `vguimatsurface.dll`, `inputsystem.dll`, `vgui2.dll`).
- `InlinedImports.cpp`: 6,709-line map of inlined CRT/Win32 imports by RVA.
- `AddressTable.hpp` / `InlinedAddresses.hpp`: engine/client address & encrypted-address tables.
