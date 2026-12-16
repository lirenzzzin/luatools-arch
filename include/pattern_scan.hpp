#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace luatools::scan {

struct Module {
    std::uintptr_t base = 0;
    std::uintptr_t text_start = 0;
    std::size_t    text_size = 0;
    std::string    path;
};

Module find_module(std::string_view name);
void*  find_pattern(const Module& m, std::string_view pattern);
void*  resolve_symbol(void* handle, const char* name);

} // namespace luatools::scan
