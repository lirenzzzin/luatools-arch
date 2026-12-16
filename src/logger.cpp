#include "logger.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unistd.h>

namespace luatools::log {

namespace {
    std::mutex g_mtx;
    Level      g_level = Level::Info;
    FILE*      g_sink  = nullptr;
    bool       g_opened = false;

    constexpr std::array<const char*, 5> kLabels = {
        "TRACE", "DEBUG", " INFO", " WARN", "ERROR"
    };

    // Steam captures stderr into its own log pipe; tailing the launcher's
    // stdout misses every log from child processes. Mirror everything to a
    // process-independent file so the full chain is visible. Path can be
    // overridden with LUATOOLS_LOG_FILE.
    FILE* sink() {
        if (g_opened) return g_sink;
        g_opened = true;
        const char* path = std::getenv("LUATOOLS_LOG_FILE");
        std::string chosen = path && *path ? path : "/tmp/luatools.log";
        g_sink = std::fopen(chosen.c_str(), "a");
        return g_sink;
    }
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

    if (FILE* f = sink(); f) {
        std::fprintf(f, "[luatools][%d][%s] %.*s\n",
                     static_cast<int>(getpid()),
                     kLabels[static_cast<int>(lvl)],
                     static_cast<int>(msg.size()), msg.data());
        std::fflush(f);
    }
}

} // namespace luatools::log
