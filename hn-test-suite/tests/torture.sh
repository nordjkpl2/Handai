#!/bin/bash
# GCC torture (gcc.c-torture/execute): each test exits 0 or calls abort(). Every file the C compiler
# builds and runs to 0 must also build and run to 0 as .hn (valid C keeps its exact meaning).
# Usage: tests/torture.sh <path to gcc/testsuite/gcc.c-torture/execute> [jobs]   (jobs: default 8 per core)
# Get it: git clone --depth 1 --filter=blob:none --sparse https://github.com/gcc-mirror/gcc.git
#         && git -C gcc sparse-checkout set gcc/testsuite/gcc.c-torture/execute
cd "$(dirname "$0")/.." || exit 1
# temp files and test exes inside the repo, which Windows Defender skips; the first script removes them on exit
if [ -z "$HN_TMP" ]; then HN_TMP=$(pwd -W 2>/dev/null || pwd)/.tmp/$$; mkdir -p "$HN_TMP"; trap 'rm -rf "$HN_TMP"' EXIT; fi
export HN_TMP TMPDIR="$HN_TMP" TMP="$HN_TMP" TEMP="$HN_TMP"
[ -d "$1" ] || { echo "usage: $0 <execute dir> [jobs]"; exit 2; }
if [ -z "$HN" ]; then HN=$PWD/../handai/build/hn.exe; [ -x "$HN" ] || HN=$PWD/../handai/build/hn; fi
export HN CC=${CC:-clang}
tmp=$(mktemp -d); export tmp
one() {
  f=$1; b=$(basename "$f" .c); d="$tmp/$b"; mkdir -p "$d"
  grep -q 'dg-.*options.*-fwrapv' "$f" && CC="$CC -fwrapv"  # the test asks for it: without it, its overflow is UB
  timeout 20 $CC -w -O1 -o "$d/ref.exe" "$f" -lm >/dev/null 2>&1 || { echo "SKIP $b"; return; }
  timeout 10 "$d/ref.exe" >/dev/null 2>&1 || { echo "SKIP $b"; return; }
  cp "$f" "$d/$b.hn"; cp "$(dirname "$f")"/*.h "$d/" 2>/dev/null
  for i in $(sed -n 's/^#include "\(.*\.c\)"/\1/p' "$f"); do cp "$(dirname "$f")/$i" "$d/"; done  # #include "x.c"
  out=$(cd "$d" && CC="$CC -w -O1" timeout 30 "$HN" run "$b.hn" 2>&1); rc=$?
  if [ $rc -eq 0 ]; then echo "ok   $b"; else echo "FAIL $b (rc $rc): $(echo "$out" | tr -d '\015' | grep -m1 -i 'error\|abort' || echo "$out" | head -1)"; fi
  rm -rf "$d"
}
export -f one
ls "$1"/*.c | xargs -P "${2:-$(($(nproc) * 8))}" -I{} sh -c 'one "$@"' _ {} > "$tmp/res"
sort "$tmp/res" | grep -v '^ok ' | grep -v '^SKIP'
echo "$(grep -c '^ok ' "$tmp/res") passed, $(grep -c '^FAIL' "$tmp/res") failed, $(grep -c '^SKIP' "$tmp/res") skipped (C compiler refuses or aborts)"
rm -rf "$tmp"
