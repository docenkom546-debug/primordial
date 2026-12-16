#include "primordial/engine/netvars.hpp"

namespace primordial::engine {

namespace {
using GetAllClassesFn = ClientClass*(__thiscall*)(void* ecx);

constexpr std::uint64_t make_key(std::uint32_t table_hash, std::uint32_t prop_hash) noexcept {
    return (static_cast<std::uint64_t>(table_hash) << 32) | prop_hash;
}
} // namespace

bool NetvarManager::initialize(void* base_client) noexcept {
    if (!base_client) {
        return false;
    }
    void** vtable = *reinterpret_cast<void***>(base_client);
    if (!vtable || !vtable[8]) {
        return false;
    }
    const auto get_all_classes = reinterpret_cast<GetAllClassesFn>(vtable[8]);
    ClientClass* cc = get_all_classes(base_client);
    if (!cc) {
        return false;
    }

    offsets_.clear();
    for (; cc != nullptr; cc = cc->next) {
        if (cc->recv_table) {
            dump_table(cc->recv_table->net_table_name, cc->recv_table, 0);
        }
    }
    return !offsets_.empty();
}

void NetvarManager::dump_table(const char* table_name, RecvTable* table,
                               std::int32_t base_offset) {
    if (!table_name || !table || !table->props) {
        return;
    }
    const std::uint32_t table_hash = fnv1a_str(table_name);
    for (int i = 0; i < table->num_props; ++i) {
        RecvProp& prop = table->props[i];
        if (!prop.var_name) {
            continue;
        }
        if (prop.data_table && prop.data_table->num_props > 0) {
            dump_table(table_name, prop.data_table, base_offset + prop.offset);
            if (base_offset + prop.offset == 0 && prop.data_table->net_table_name) {
                dump_table(prop.data_table->net_table_name, prop.data_table, 0);
            }
        }
        const std::uint32_t prop_hash = fnv1a_str(prop.var_name);
        offsets_[make_key(table_hash, prop_hash)] = base_offset + prop.offset;
    }
}

std::int32_t NetvarManager::get_offset(std::uint32_t table_hash,
                                       std::uint32_t prop_hash) const noexcept {
    const auto it = offsets_.find(make_key(table_hash, prop_hash));
    return it != offsets_.end() ? it->second : 0;
}

} // namespace primordial::engine
