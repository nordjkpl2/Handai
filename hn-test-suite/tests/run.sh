#!/bin/sh
# Usage: tests/run.sh   (from anywhere). Needs build/hn and a C compiler ($CC, default clang) on PATH.
cd "$(dirname "$0")/.." || exit 1
if [ -z "$HN" ]; then HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn; fi  # HN=./build-x/hn.exe picks another build; .exe first: `hn out` may create a build/hn/ folder
export HN_LIB=tests/lib  # packages made for the tests; lib/ is still found beside hn
pass=0; failn=0
ok()  { pass=$((pass+1)); echo "ok   $1"; }
bad() { failn=$((failn+1)); echo "FAIL $1: $2"; }

# Windows executables print CRLF; compare with CR removed (octal 015).
for f in tests/run/*.hn; do
  exp="${f%.hn}.out"; out=$($HN run "$f" 2>&1 | tr -d '\015')
  extra=  # `// not-in-c: a b`: names that must not reach the generated C (unused parts of a package)
  for name in $(sed -n 's|^// not-in-c: *||p' "$f" | tr -d '
'); do
    if $HN "$f" | grep -qw "$name"; then extra="$extra $name"; fi
  done
  if [ -n "$extra" ]; then bad "$f" "unused code in the C:$extra"
  elif [ "$out" = "$(cat "$exp")" ]; then ok "$f"; else bad "$f" "output differs"; echo "$out" | diff - "$exp" | head -5; fi
done

for f in tests/fail/*.hn; do
  err=$($HN run "$f" 2>&1 >/dev/null); rc=$?
  want=$(sed -n 's|^// expect-error: *||p' "$f" | head -1)
  warn=$(sed -n 's|^// expect-warning: *||p' "$f" | head -1)
  if [ -n "$want" ]; then
    if [ $rc -ne 0 ] && echo "$err" | grep -qF "$want"; then ok "$f"; else bad "$f" "expected error '$want', got rc=$rc: $err"; fi
  elif [ -n "$warn" ]; then
    if [ $rc -eq 0 ] && echo "$err" | grep -qF "$warn"; then ok "$f"; else bad "$f" "expected warning '$warn' and success, got rc=$rc: $err"; fi
  fi
done

# owned<T> programs: right output, every allocation freed (tests/leak.h counts them), and clean under
# AddressSanitizer (use after free, double free) when the C compiler has it.
CC=${CC:-clang}; tmp=${TMPDIR:-${TEMP:-/tmp}}/hn_mem.$$; mkdir -p "$tmp"
echo 'int main(void) { return 0; }' > "$tmp/a.c"
asan=; $CC -fsanitize=address "$tmp/a.c" -o "$tmp/a.exe" 2>/dev/null && "$tmp/a.exe" 2>/dev/null && asan=1
[ -n "$asan" ] || echo "note: no AddressSanitizer here, only counting allocations"
for f in tests/mem/*.hn; do
  exp="${f%.hn}.out"
  if ! $HN "$f" -o "$tmp/m.c"; then bad "$f" "does not build"; continue; fi
  cc="$CC"; head -1 "$tmp/m.c" | grep -q 'c++' && cc="${CXX:-clang++} -x c++ -std=c++26"
  if ! $cc -w -include tests/leak.h "$tmp/m.c" -o "$tmp/m.exe"; then bad "$f" "does not build"; continue; fi
  out=$("$tmp/m.exe" 2>"$tmp/m.err" | tr -d '\015'); leak=$(tr -d '\015' < "$tmp/m.err")
  if [ "$out" != "$(cat "$exp")" ]; then bad "$f" "output differs"; continue; fi
  case "$leak" in "leak: 0"|"") ;; *) bad "$f" "$leak"; continue ;; esac
  if [ -n "$asan" ]; then
    $cc -w -g -fsanitize=address "$tmp/m.c" -o "$tmp/s.exe" && "$tmp/s.exe" >/dev/null 2>"$tmp/s.err" || { bad "$f" "AddressSanitizer"; head -5 "$tmp/s.err"; continue; }
  fi
  ok "$f"
done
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
# --emit=asm: the build's command with -S
if $HN --emit=asm tests/abi/lib.hn -o "$tmp/lib.s" 2>/dev/null && grep -q 'hdn_add:' "$tmp/lib.s"; then ok "emit asm"; else bad "emit asm" "no hdn_add in lib.s"; fi
# --emit=binary: the built exe as text bits; first line is offset 0, then 8 bytes of 0/1
if $HN --emit=binary tests/run/additions.hn -o "$tmp/a.bits.txt" 2>/dev/null && head -1 "$tmp/a.bits.txt" | grep -qE '^00000000:( [01]{8}){8}$'; then ok "emit binary"; else bad "emit binary" "bad a.bits.txt"; fi
rm -rf "$tmp" "$odd"

# what hn says about the bugs of tests/safety (the Rust side is only run by hand: tests/safety.sh)
if sh tests/safety.sh --check; then pass=$((pass+1)); else failn=$((failn+1)); fi

echo "$pass passed, $failn failed"
[ $failn -eq 0 ]
