#pragma once

#include "primordial/core/types.hpp"

#include <cstdint>
#include <unordered_map>

namespace primordial::engine {

struct RecvTable;

struct RecvProp {
    char* var_name{};
    int recv_type{};
    int flags{};
    int string_buffer_size{};
    bool inside_array{};
    const void* extra_data{};
    RecvProp* array_prop{};
    void* array_length_proxy{};
    void* proxy_fn{};
    void* data_table_proxy_fn{};
    RecvTable* data_table{};
    int offset{};
    int element_stride{};
    int elements{};
    const char* parent_array_prop_name{};
};

struct RecvTable {
    RecvProp* props{};
    int num_props{};
    void* decoder{};
    char* net_table_name{};
    bool initialized{};
    bool in_main_list{};
};

struct ClientClass {
    void* create_fn{};
    void* create_event_fn{};
    char* network_name{};
    RecvTable* recv_table{};
    ClientClass* next{};
    int class_id{};
};

class NetvarManager {
public:
    bool initialize(void* base_client) noexcept;
    [[nodiscard]] std::int32_t get_offset(std::uint32_t table_hash,
                                          std::uint32_t prop_hash) const noexcept;

private:
    void dump_table(const char* table_name, RecvTable* table, std::int32_t base_offset);
    std::unordered_map<std::uint64_t, std::int32_t> offsets_;
};

constexpr std::uint32_t fnv1a_str(const char* str) noexcept {
    std::uint32_t hash = 0x811C9DC5u;
    while (*str) {
        hash = (hash ^ static_cast<std::uint8_t>(*str++)) * 16777619u;
    }
    return hash;
}

} // namespace primordial::engine
