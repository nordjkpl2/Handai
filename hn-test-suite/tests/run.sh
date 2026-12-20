#!/bin/sh
# Usage: tests/run.sh   (from anywhere). Needs build/hn and a C compiler ($CC, default clang) on PATH.
# JOBS=n sets how many tests run at once (default: 3 per core).
cd "$(dirname "$0")/.." || exit 1
# temp files and test exes inside the repo, which Windows Defender skips; the first script removes them on exit
if [ -z "$HN_TMP" ]; then HN_TMP=$(pwd -W 2>/dev/null || pwd)/.tmp/$$; mkdir -p "$HN_TMP"; trap 'rm -rf "$HN_TMP"' EXIT; fi
export HN_TMP TMPDIR="$HN_TMP" TMP="$HN_TMP" TEMP="$HN_TMP"
if [ -z "$HN" ]; then HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn; fi  # HN=./build-x/hn.exe picks another build; .exe first: `hn out` may create a build/hn/ folder
export HN HN_LIB=tests/lib  # packages made for the tests; lib/ is still found beside hn

# one test, run in parallel by the parent below: prints `ok NAME` or `FAIL NAME: why`
if [ "$1" = --one ]; then
  f=$2; t=$(mktemp -d)
  ok()  { echo "ok   $f"; }
  bad() { echo "FAIL $f: $1"; }
  case "$f" in
  tests/run/*)
    exp="${f%.hn}.out"; out=$($HN run "$f" 2>&1 | tr -d '\015')
    extra=  # `// not-in-c: a b`: names that must not reach the generated C (unused parts of a package)
    for name in $(sed -n 's|^// not-in-c: *||p' "$f" | tr -d '\015'); do
      if $HN "$f" | grep -qw "$name"; then extra="$extra $name"; fi
    done
    if [ -n "$extra" ]; then bad "unused code in the C:$extra"
    elif [ "$out" = "$(cat "$exp")" ]; then ok; else bad "output differs"; echo "$out" | diff - "$exp" | head -5; fi ;;
  tests/fail/*)
    want=$(sed -n 's|^// expect-error: *||p' "$f" | head -1)
    warn=$(sed -n 's|^// expect-warning: *||p' "$f" | head -1)
    # hn's warnings come from translating: a warning test needs no C compiler nor run
    if [ -n "$warn" ] && [ -z "$want" ]; then err=$($HN "$f" -o "$t/o.c" 2>&1 >/dev/null); rc=$?
    else err=$($HN run "$f" 2>&1 >/dev/null); rc=$?; fi
    if [ -n "$want" ]; then
      if [ $rc -ne 0 ] && echo "$err" | grep -qF "$want"; then ok; else bad "expected error '$want', got rc=$rc: $err"; fi
    elif [ -n "$warn" ]; then
      if [ $rc -eq 0 ] && echo "$err" | grep -qF "$warn"; then ok; else bad "expected warning '$warn' and success, got rc=$rc: $err"; fi
    fi ;;
  tests/mem/*)
    exp="${f%.hn}.out"
    if ! $HN "$f" -o "$t/m.c"; then bad "does not build"
    else
      cc="$CC"; head -1 "$t/m.c" | grep -q 'c++' && cc="${CXX:-clang++} -x c++ -std=c++26"
      if ! $cc -w -include tests/leak.h "$t/m.c" -o "$t/m.exe"; then bad "does not build"
      else
        out=$("$t/m.exe" 2>"$t/m.err" | tr -d '\015'); leak=$(tr -d '\015' < "$t/m.err")
        if [ "$out" != "$(cat "$exp")" ]; then bad "output differs"
        else case "$leak" in
          "leak: 0"|"")
            if [ -n "$HN_ASAN" ] && ! { $cc -w -g -fsanitize=address "$t/m.c" -o "$t/s.exe" && "$t/s.exe" >/dev/null 2>"$t/s.err"; }; then
              bad "AddressSanitizer"; head -5 "$t/s.err"
            else ok; fi ;;
          *) bad "$leak" ;;
        esac; fi
      fi
    fi ;;
  esac
  rm -rf "$t"; exit 0
fi

ok()  { echo "ok   $1"; }
bad() { echo "FAIL $1: $2"; }
CC=${CC:-clang}; tmp=${TMPDIR:-${TEMP:-/tmp}}/hn_mem.$$; mkdir -p "$tmp"
echo 'int main(void) { return 0; }' > "$tmp/a.c"
# owned<T> programs: right output, every allocation freed (tests/leak.h counts them), and clean under
# AddressSanitizer (use after free, double free) when the C compiler has it.
HN_ASAN=; $CC -fsanitize=address "$tmp/a.c" -o "$tmp/a.exe" 2>/dev/null && "$tmp/a.exe" 2>/dev/null && HN_ASAN=1
[ -n "$HN_ASAN" ] || echo "note: no AddressSanitizer here, only counting allocations"
export CC CXX HN_ASAN

# the checks below share $tmp, so they run one after another, but beside the per-file tests
{
# paths reach the C compiler's command line: shell characters there must stay text
odd="$tmp/a b\$(echo x)'c&"; mkdir -p "$odd"; cp tests/run/additions.hn "$odd/p.hn"
out=$($HN run "$odd/p.hn" 2>&1 | tr -d '\015')
if [ "$out" = "$(cat tests/run/additions.out)" ]; then ok "odd path"; else bad "odd path" "$out"; fi
# a .hn called from C and C++ through its generated header (tests/abi), also with the .hn written as C++
cp tests/abi/main.c tests/abi/main.cpp "$tmp/"
if $HN tests/abi/lib.hn -o "$tmp/lib.h" && $HN tests/abi/lib.hn -o "$tmp/lib.c" && $HN --emit=c++ tests/abi/lib.hn -o "$tmp/lib2.cpp" &&
   $CC -w -c "$tmp/lib.c" -o "$tmp/lib.o" && ${CXX:-clang++} -w -c "$tmp/lib2.cpp" -o "$tmp/lib2.o" &&
   $CC -std=c99 -Wall -Werror "$tmp/main.c" "$tmp/lib.o" -o "$tmp/c.exe" &&
   ${CXX:-clang++} -std=c++17 -Wall -Werror "$tmp/main.cpp" "$tmp/lib.o" -o "$tmp/p.exe" &&
   ${CXX:-clang++} -std=c++17 "$tmp/main.cpp" "$tmp/lib2.o" -o "$tmp/p2.exe"; then
  out=$("$tmp/c.exe"; "$tmp/p.exe"; "$tmp/p2.exe"); out=$(echo "$out" | tr -d '\015')
  if [ "$out" = "$(printf '5 10 2 3\n5 10 2 3\n5 10 2 3')" ]; then ok "abi C/C++ callers"; else bad "abi C/C++ callers" "$out"; fi
else bad "abi C/C++ callers" "does not build"; fi
# the same callers with `#include "lib.hn"`: hn build writes the header and compiles the .hn with them
out=$($HN run tests/abi/inc.c 2>&1; $HN run tests/abi/inc.cpp 2>&1); out=$(echo "$out" | tr -d '\015')
if [ "$out" = "$(printf '5 10 2 3\n5 10 2 3')" ]; then ok "abi #include .hn"; else bad "abi #include .hn" "$out"; fi
# 'hn out' keeps the command: it compiles copies of the callers that include the written header
mkdir "$tmp/out" && cp tests/abi/inc.c tests/abi/lib.hn "$tmp/out/"
hn_abs=$(cd "$(dirname "$HN")" && pwd)/$(basename "$HN")
out=$(cd "$tmp/out" && "$hn_abs" out inc.c 2>/dev/null && sh -c "$(tail -1 build/hn/.parameters)" && ./lib 2>&1); out=$(echo "$out" | tr -d '\015')
if [ "$out" = "5 10 2 3" ]; then ok "abi hn out #include .hn"; else bad "abi hn out #include .hn" "$out"; fi
# two .c files: a.c's typedef T must not reach b.c, where T is an array (a leak warns "memory not checked")
out=$($HN run tests/twoc/a.c tests/twoc/b.c 2>&1 | tr -d '\015')
if [ "$out" = "14" ]; then ok "typedefs per .c file"; else bad "typedefs per .c file" "$out"; fi
# --emit=asm: the build's command with -S
if $HN --emit=asm tests/abi/lib.hn -o "$tmp/lib.s" 2>/dev/null && grep -q 'hdn_add:' "$tmp/lib.s"; then ok "emit asm"; else bad "emit asm" "no hdn_add in lib.s"; fi
# --emit=binary: the built exe as text bits; first line is offset 0, then 8 bytes of 0/1
if $HN --emit=binary tests/run/additions.hn -o "$tmp/a.bits.txt" 2>/dev/null && head -1 "$tmp/a.bits.txt" | grep -qE '^00000000:( [01]{8}){8}$'; then ok "emit binary"; else bad "emit binary" "bad a.bits.txt"; fi
} > "$tmp/tail" 2>&1 &
# what hn says about the bugs of tests/safety (the Rust side is only run by hand: tests/safety.sh)
sh tests/safety.sh --check > "$tmp/safety" 2>&1 &
# Windows executables print CRLF; compare with CR removed (octal 015).
ls tests/run/*.hn tests/fail/*.hn tests/mem/*.hn | xargs -P "${JOBS:-$(($(nproc) * 3))}" -n 1 sh tests/run.sh --one > "$tmp/res"
wait
sort -s -k2,2 "$tmp/res" | cat - "$tmp/tail" "$tmp/safety" | grep -v '^ok '
pass=$(cat "$tmp/res" "$tmp/tail" "$tmp/safety" | grep -c '^ok '); failn=$(cat "$tmp/res" "$tmp/tail" "$tmp/safety" | grep -c '^FAIL')
rm -rf "$tmp"
echo "$pass passed, $failn failed"
[ $failn -eq 0 ]
