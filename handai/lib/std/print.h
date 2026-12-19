// std/print.h: backs `print` from <std>. Plain text goes to hn_print, formatted to printf (same buffer).
// Output collects in a 64 KiB buffer. Pipes/files are already buffered by C, so there it just grows.
// On a terminal we also flush before the program blocks or crashes, so nothing seems stuck.
#pragma once
#include <signal.h>
#include <stdio.h>

// HN_TTY(): is stdout (file descriptor 1) a terminal? The function is declared by hand, so that <io.h> and
// <unistd.h> and all their names stay out of the program.
#ifdef __cplusplus
#define HN_C extern "C"
#else
#define HN_C
#endif
#ifdef _WIN32
HN_C int _isatty(int);
#define HN_TTY() _isatty(1)
#else
HN_C int isatty(int);
#define HN_TTY() isatty(1)
#endif

static char hn_buf[1 << 16];  // the stdout buffer, 64 KiB
static int hn_tty;            // set by hn_init: stdout is a terminal

// Signal handler, installed only on a terminal: what was printed still reaches the screen when the program dies.
static void hn_crash(int sig) {
    fflush(stdout);
    signal(sig, SIG_DFL);  // the fault (or abort) then goes on as usual
}

// Called by the compiler as the first statement of `main` (`start=` in std.hn): installs the buffer.
static void hn_init(void) {
    setvbuf(stdout, hn_buf, _IOFBF, sizeof hn_buf);
    hn_tty = HN_TTY();
    if (!hn_tty) return;
    signal(SIGSEGV, hn_crash);
    signal(SIGABRT, hn_crash);
    signal(SIGFPE, hn_crash);
    signal(SIGILL, hn_crash);
}

// Written by the compiler before a C call that waits, such as input or sleep (`sync=` and `waits` in std.hn):
// on a terminal, shows what is still in the buffer.
static inline void hn_sync(void) {
    if (hn_tty) fflush(stdout);
}

// `print` of a constant text (`text=` in std.hn): `n` bytes copied into the buffer, no format parsing at run time.
static inline void hn_print(const char* p, size_t n) { fwrite(p, 1, n, stdout); }
