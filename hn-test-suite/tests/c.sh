#!/bin/sh
# C conformance: every tests/c/*.c is valid C and must behave under hn exactly as under the C compiler, both
#   as a .c file (compiled as written; hn only reads it for the memory warnings), and
#   as a .hn file (translated: valid C keeps its exact meaning).
# Usage: tests/c.sh [-v]   (-v also lists the .c files whose memory hn could not check)
cd "$(dirname "$0")/.." || exit 1
if [ -z "$HN" ]; then HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn; fi  # HN=./build-x/hn.exe picks another build
CC=${CC:-clang}
tmp=$(mktemp -d); pass=0; failn=0; unchecked=0
cp tests/c/*.h "$tmp/"
for f in tests/c/*.c; do
  flags=$(sed -n '1s|^// cc: *||p' "$f" | tr -d '\015')  # a first line `// cc: -std=gnu2x` for newer C
  $CC -w $flags -o "$tmp/ref.exe" "$f" -lm 2>"$tmp/ref.log" || { echo "SKIP $f (the C compiler refuses it)"; continue; }
  want=$("$tmp/ref.exe" 2>&1 | tr -d '\015')
  hnf="$tmp/$(basename "$f" .c).hn"; cp "$f" "$hnf"
  # hn's warnings share stderr with the program, whose stderr the reference keeps: take hn's lines out
  all=$(CC="$CC $flags" $HN run "$f" 2>&1 | tr -d '\015')
  asC=$(echo "$all" | grep -v '^tests/c/[^:]*:[0-9]*:[0-9]*: warning: ')
  if echo "$all" | grep -q ': warning: memory not checked'; then
    unchecked=$((unchecked+1)); [ "$1" = -v ] && echo "$all" | grep ': warning: memory not checked'
  fi
  asHn=$(CC="$CC $flags" $HN run "$hnf" 2>&1 | tr -d '\015')
  if [ "$asC" != "$want" ]; then failn=$((failn+1)); echo "FAIL $f (as .c): $(echo "$asC" | head -1)"
  elif [ "$asHn" != "$want" ]; then failn=$((failn+1)); echo "FAIL $f (as .hn): $(echo "$asHn" | head -1)"
  else pass=$((pass+1)); [ "$1" = -v ] && echo "ok   $f"; fi
done
rm -rf "$tmp"
echo "$pass passed, $failn failed ($unchecked .c files without the memory check)"
[ $failn -eq 0 ]
