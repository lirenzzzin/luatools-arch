#include "luatools.hpp"
#include "logger.hpp"

#include <atomic>
#include <chrono>
#include <sys/inotify.h>
#include <sys/select.h>
#include <thread>
#include <unistd.h>

namespace luatools {

bool        reload_script(const fs::path& script, const SteamPaths& paths);
std::size_t load_all_scripts(const SteamPaths& paths);

namespace {

std::atomic<bool> g_run{false};
std::thread       g_thread;

void watch_loop(SteamPaths paths) {
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) {
        LT_ERROR("inotify_init1 failed");
        return;
    }
    int wd = inotify_add_watch(fd, paths.stplug_in.c_str(),
                               IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE);
    if (wd < 0) {
        LT_WARN("inotify_add_watch({}) failed", paths.stplug_in.string());
        close(fd);
        return;
    }

    constexpr std::size_t kBufSize = 8192;
    alignas(inotify_event) char buf[kBufSize];

    while (g_run.load(std::memory_order_acquire)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        timeval tv{0, 500 * 1000};
        int sel = select(fd + 1, &rfds, nullptr, nullptr, &tv);
        if (sel <= 0) continue;

        ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) continue;

        bool any = false;
        for (char* p = buf; p < buf + n; ) {
            auto* ev = reinterpret_cast<inotify_event*>(p);
            if (ev->len > 0) {
                std::string name(ev->name);
                if (name.ends_with(".lua") || name.ends_with(".manifest")) {
                    LT_INFO("change detected: {}", name);
                    any = true;
                }
            }
            p += sizeof(inotify_event) + ev->len;
        }
        if (any) {
            // Full rebuild keeps state consistent — scripts are cheap.
            Registry::instance().clear();
            load_all_scripts(paths);
        }
    }

    inotify_rm_watch(fd, wd);
    close(fd);
}

} // namespace

void start_watcher(const SteamPaths& paths) {
    if (g_run.exchange(true)) return;
    g_thread = std::thread(watch_loop, paths);
}

void stop_watcher() {
    if (!g_run.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
}

} // namespace luatools
