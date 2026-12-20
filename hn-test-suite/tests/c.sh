#!/bin/sh
# C conformance: every tests/c/*.c is valid C and must behave under hn exactly as under the C compiler, both
#   as a .c file (compiled as written; hn only reads it for the memory warnings), and
#   as a .hn file (translated: valid C keeps its exact meaning).
# Usage: tests/c.sh [-v]   (-v also lists the .c files whose memory hn could not check)
# JOBS=n sets how many files run at once (default: 8 per core).
cd "$(dirname "$0")/.." || exit 1
# temp files and test exes inside the repo, which Windows Defender skips; the first script removes them on exit
if [ -z "$HN_TMP" ]; then HN_TMP=$(pwd -W 2>/dev/null || pwd)/.tmp/$$; mkdir -p "$HN_TMP"; trap 'rm -rf "$HN_TMP"' EXIT; fi
export HN_TMP TMPDIR="$HN_TMP" TMP="$HN_TMP" TEMP="$HN_TMP"
if [ -z "$HN" ]; then HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn; fi  # HN=./build-x/hn.exe picks another build

# one file, run in parallel by the parent below: prints ok/FAIL/SKIP, plus `UNCHECKED` lines
if [ "$1" = --one ]; then
  v=$2; f=$3; tmp=$(mktemp -d); cp tests/c/*.h "$tmp/"
  flags=$(sed -n '1s|^// cc: *||p' "$f" | tr -d '\015')  # a first line `// cc: -std=gnu2x` for newer C
  if ! $CC -w $flags -o "$tmp/ref.exe" "$f" -lm 2>"$tmp/ref.log"; then echo "SKIP $f (the C compiler refuses it)"; rm -rf "$tmp"; exit 0; fi
  want=$("$tmp/ref.exe" 2>&1 | tr -d '\015')
  hnf="$tmp/$(basename "$f" .c).hn"; cp "$f" "$hnf"
  # hn's warnings share stderr with the program, whose stderr the reference keeps: take hn's lines out
  all=$(CC="$CC $flags" $HN run "$f" 2>&1 | tr -d '\015')
  asC=$(echo "$all" | grep -v '^tests/c/[^:]*:[0-9]*:[0-9]*: warning: ')
  if echo "$all" | grep -q ': warning: memory not checked'; then
    echo "UNCHECKED $f"; [ "$v" = -v ] && echo "$all" | grep ': warning: memory not checked'
  fi
  asHn=$(CC="$CC $flags" $HN run "$hnf" 2>&1 | tr -d '\015')
  if [ "$asC" != "$want" ]; then echo "FAIL $f (as .c): $(echo "$asC" | head -1)"
  elif [ "$asHn" != "$want" ]; then echo "FAIL $f (as .hn): $(echo "$asHn" | head -1)"
  else echo "ok   $f"; fi
  rm -rf "$tmp"; exit 0
fi

CC=${CC:-clang}; tmp=$(mktemp -d)
echo 'int main(void) { return 0; }' > "$tmp/a.c"
export HN CC
ls tests/c/*.c | xargs -P "${JOBS:-$(($(nproc) * 8))}" -n 1 sh tests/c.sh --one "$1" > "$tmp/res"
sort -s -k2,2 "$tmp/res" | if [ "$1" = -v ]; then grep -v '^UNCHECKED'; else grep -v '^ok \|^UNCHECKED'; fi
pass=$(grep -c '^ok ' "$tmp/res"); failn=$(grep -c '^FAIL' "$tmp/res"); unchecked=$(grep -c '^UNCHECKED' "$tmp/res")
rm -rf "$tmp"
echo "$pass passed, $failn failed ($unchecked .c files without the memory check)"
[ $failn -eq 0 ]
