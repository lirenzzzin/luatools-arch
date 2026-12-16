// Loads the mmap'd .text of a shared object and scans it for a pattern-mask.
// "48 89 5C 24 ?? 48 89 74" — ?? is a wildcard, anything else is a byte match.

#include "pattern_scan.hpp"
#include "logger.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace luatools::scan {

namespace {

int phdr_cb(dl_phdr_info* info, std::size_t, void* data) {
    auto* out = static_cast<std::vector<Module>*>(data);
    if (!info->dlpi_name || !*info->dlpi_name) return 0;

    Module m;
    m.base = info->dlpi_addr;
    m.path = info->dlpi_name;
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type == PT_LOAD && (ph.p_flags & PF_X)) {
            m.text_start = info->dlpi_addr + ph.p_vaddr;
            m.text_size  = ph.p_memsz;
            break;
        }
    }
    if (m.text_start && m.text_size) out->push_back(std::move(m));
    return 0;
}

std::vector<std::uint8_t> parse_pattern(std::string_view pat, std::string& mask) {
    std::vector<std::uint8_t> out;
    mask.clear();
    for (std::size_t i = 0; i < pat.size(); ) {
        while (i < pat.size() && pat[i] == ' ') ++i;
        if (i >= pat.size()) break;
        if (pat[i] == '?') {
            out.push_back(0);
            mask.push_back('?');
            i += (i + 1 < pat.size() && pat[i + 1] == '?') ? 2 : 1;
        } else {
            char hex[3] = {pat[i], pat[i + 1], 0};
            out.push_back(static_cast<std::uint8_t>(std::strtoul(hex, nullptr, 16)));
            mask.push_back('x');
            i += 2;
        }
    }
    return out;
}

} // namespace

Module find_module(std::string_view name) {
    std::vector<Module> mods;
    dl_iterate_phdr(phdr_cb, &mods);
    for (auto& m : mods) {
        if (m.path.find(name) != std::string::npos) return m;
    }
    return {};
}

void* find_pattern(const Module& m, std::string_view pattern) {
    std::string mask;
    auto bytes = parse_pattern(pattern, mask);
    if (bytes.empty()) return nullptr;

    auto* base = reinterpret_cast<const std::uint8_t*>(m.text_start);
    const std::size_t n = m.text_size;
    const std::size_t p = bytes.size();
    if (p > n) return nullptr;

    for (std::size_t i = 0; i + p <= n; ++i) {
        bool hit = true;
        for (std::size_t j = 0; j < p; ++j) {
            if (mask[j] == 'x' && base[i + j] != bytes[j]) { hit = false; break; }
        }
        if (hit) return const_cast<std::uint8_t*>(base + i);
    }
    return nullptr;
}

void* resolve_symbol(void* handle, const char* name) {
    dlerror();
    void* p = dlsym(handle, name);
    if (const char* e = dlerror()) {
        LT_TRACE("dlsym({}): {}", name, e);
        return nullptr;
    }
    return p;
}

} // namespace luatools::scan
