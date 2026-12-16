#pragma once

#include <cstdio>
#include <format>
#include <mutex>
#include <string>
#include <string_view>

namespace luatools::log {

enum class Level { Trace, Debug, Info, Warn, Error };

void set_level(Level lvl);
void write(Level lvl, std::string_view msg);

template <typename... Args>
inline void log(Level lvl, std::format_string<Args...> fmt, Args&&... args) {
    write(lvl, std::format(fmt, std::forward<Args>(args)...));
}

#define LT_TRACE(...) ::luatools::log::log(::luatools::log::Level::Trace, __VA_ARGS__)
#define LT_DEBUG(...) ::luatools::log::log(::luatools::log::Level::Debug, __VA_ARGS__)
#define LT_INFO(...)  ::luatools::log::log(::luatools::log::Level::Info,  __VA_ARGS__)
#define LT_WARN(...)  ::luatools::log::log(::luatools::log::Level::Warn,  __VA_ARGS__)
#define LT_ERROR(...) ::luatools::log::log(::luatools::log::Level::Error, __VA_ARGS__)

} // namespace luatools::log
