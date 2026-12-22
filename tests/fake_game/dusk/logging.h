#pragma once
// Dusklight's log for the tests that compile the game's own files (tools/patched_game_files.py): the real
// header needs its formatting library.
struct NoLog {
    template <class... A> void debug(A&&...) const {}
    template <class... A> void info(A&&...) const {}
    template <class... A> void warn(A&&...) const {}
    template <class... A> void error(A&&...) const {}
    template <class... A> void fatal(A&&...) const {}
};
inline constexpr NoLog DuskLog;
#define STUB_LOG()
#define STUB_RET(...) return __VA_ARGS__;
