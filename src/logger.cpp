#include "logger.hpp"

#include <array>
#include <cstdio>
#include <mutex>

namespace luatools::log {

namespace {
    std::mutex g_mtx;
    Level      g_level = Level::Info;

    constexpr std::array<const char*, 5> kLabels = {
        "TRACE", "DEBUG", " INFO", " WARN", "ERROR"
    };
}

void set_level(Level lvl) {
    std::scoped_lock lk(g_mtx);
    g_level = lvl;
}

void write(Level lvl, std::string_view msg) {
    std::scoped_lock lk(g_mtx);
    if (static_cast<int>(lvl) < static_cast<int>(g_level)) return;

    std::fprintf(stderr, "[luatools][%s] %.*s\n",
                 kLabels[static_cast<int>(lvl)],
                 static_cast<int>(msg.size()), msg.data());
    std::fflush(stderr);
}

} // namespace luatools::log
