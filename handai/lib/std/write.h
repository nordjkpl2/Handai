// std/write.h: backs `write` from <std>, unbuffered (WriteFile on Windows, write(2) elsewhere).
// C's write(fd, buf, n) still works: ours only with a string literal first.
// At least one syscall per call, so for lots of small output use print.
#pragma once
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN  // smaller <windows.h>, compiles faster
#endif
#ifndef NOMINMAX
#define NOMINMAX  // no `min` / `max` macros over the program's own names
#endif
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>
#endif

// `write` of a constant text (`text=` in std.hn): sends `n` bytes of `p` to stdout, going on after partial writes.
// Gives up silently on error.
static void hn_write(const char* p, size_t n) {
    fflush(stdout);  // keep order with print, which is buffered
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    while (n) {
        DWORD w = 0;
        // WriteFile takes a 32-bit size: at most 1 GiB per call
        if (!WriteFile(h, p, n > 0x40000000u ? 0x40000000u : (DWORD)n, &w, NULL) || !w) return;
        p += w;
        n -= w;
    }
#else
    while (n) {
        long long w = (long long)write(1, p, n);
        if (w < 0) { if (errno == EINTR) continue; return; }
        p += w;
        n -= (size_t)w;
    }
#endif
}

// `write` with values (`values=` in std.hn): printf-style. Formats on the stack up to 511 characters, longer
// text takes one malloc. Nothing is written if that malloc fails.
static void hn_writef(const char* fmt, ...) {
    char buf[512];
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);  // vsnprintf consumes a va_list, the long case needs a second one
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n >= 0 && (size_t)n < sizeof buf) {
        hn_write(buf, (size_t)n);
    } else if (n >= 0) {
        char* big = (char*)malloc((size_t)n + 1);
        if (big) { vsnprintf(big, (size_t)n + 1, fmt, ap2); hn_write(big, (size_t)n); free(big); }
    }
    va_end(ap2);
}
