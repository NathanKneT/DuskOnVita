#pragma once
// Aurora's log and its GX state header, cut down to what the lib/dolphin/gx sources of
// tests/gx_commands_test.cpp use (no fmt, no renderer).
#include <cstdio>
#include <cstdlib>
namespace aurora {
struct Module {
  const char* name;
  explicit constexpr Module(const char* name) noexcept : name(name) {}
  template <typename... T> void debug(const char*, T&&...) const noexcept {}
  template <typename... T> void info(const char*, T&&...) const noexcept {}
  template <typename... T> void warn(const char*, T&&...) const noexcept {}
  template <typename... T> void error(const char*, T&&...) const noexcept {}
  template <typename... T> [[noreturn]] void fatal(const char* text, T&&...) const noexcept {
    std::fprintf(stderr, "%s: %s\n", name, text);
    std::abort();
  }
};
}
