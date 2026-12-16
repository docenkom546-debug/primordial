#include "primordial/engine/pattern_scan.hpp"

#include <cstddef>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace primordial::engine {

namespace {

struct PatternByte {
    std::uint8_t value{};
    bool wildcard{false};
};

std::vector<PatternByte> parse_ida_pattern(const char* pattern) {
    std::vector<PatternByte> bytes;
    if (!pattern) {
        return bytes;
    }

    const char* cur = pattern;
    while (*cur) {
        while (*cur == ' ') {
            ++cur;
        }
        if (!*cur) {
            break;
        }
        if (*cur == '?') {
            bytes.push_back({0, true});
            ++cur;
            if (*cur == '?') {
                ++cur;
            }
        } else {
            auto hex_val = [](char c) -> std::uint8_t {
                if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
                if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
                if (c >= 'A' && c <= 'F') return static_cast<std::uint8_t>(c - 'A' + 10);
                return 0;
            };
            const std::uint8_t hi = hex_val(*cur++);
            const std::uint8_t lo = *cur ? hex_val(*cur++) : 0;
            bytes.push_back({static_cast<std::uint8_t>((hi << 4) | lo), false});
        }
    }
    return bytes;
}

} // namespace

std::uintptr_t find_pattern(const char* module_name, const char* ida_pattern) noexcept {
    HMODULE mod = GetModuleHandleA(module_name);
    if (!mod || !ida_pattern) {
        return 0;
    }

    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(
        reinterpret_cast<const std::uint8_t*>(mod) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return 0;
    }

    const auto bytes = parse_ida_pattern(ida_pattern);
    if (bytes.empty()) {
        return 0;
    }

    const auto* scan_start = reinterpret_cast<const std::uint8_t*>(mod);
    const std::size_t image_size = nt->OptionalHeader.SizeOfImage;
    const std::size_t pat_len = bytes.size();
    if (image_size < pat_len) {
        return 0;
    }

    for (std::size_t i = 0; i <= image_size - pat_len; ++i) {
        bool matched = true;
        for (std::size_t j = 0; j < pat_len; ++j) {
            if (!bytes[j].wildcard && scan_start[i + j] != bytes[j].value) {
                matched = false;
                break;
            }
        }
        if (matched) {
            return reinterpret_cast<std::uintptr_t>(scan_start + i);
        }
    }

    return 0;
}

} // namespace primordial::engine
