#!/bin/sh
# What hn and rustc each say about the same bugs (tests/safety/NAME.hn and NAME.rs; ok_* are correct programs).
# Usage: tests/safety.sh [--check]   rustc is taken from $RUSTC or the PATH; without it only the hn column is filled.
# --check: fail unless hn says what tests/safety/expected.txt records (no rustc needed).
cd "$(dirname "$0")/.." || exit 1
HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn
RUSTC=${RUSTC:-$(command -v rustc)}
tmp=${TMPDIR:-${TEMP:-/tmp}}/hn_safety.$$; mkdir -p "$tmp"
now=
for f in tests/safety/*.hn; do
  name=$(basename "$f" .hn)
  msg=$($HN "$f" -o "$tmp/o.c" 2>&1)
  if echo "$msg" | grep -q ': error:'; then ours=error
  elif echo "$msg" | grep -q ': warning:'; then ours=warning
  else ours=silent; fi
  rust=-
  if [ -n "$RUSTC" ]; then
    if "$RUSTC" --edition 2021 --emit=metadata -A warnings -o "$tmp/o.rmeta" "tests/safety/$name.rs" 2>"$tmp/rs"; then rust=accepted
    else rust="error $(grep -o 'E[0-9][0-9][0-9][0-9]' "$tmp/rs" | head -1)"; fi
  fi
  now="$now$name $ours
"
  [ "$1" = --check ] || printf '%-26s hn: %-8s rust: %s\n' "$name" "$ours" "$rust"
done
rm -rf "$tmp"
if [ "$1" = --check ]; then
  if [ "$(printf '%s' "$now")" = "$(tr -d '\015' < tests/safety/expected.txt)" ]; then echo "ok   tests/safety"
  else echo "FAIL tests/safety: hn's answers changed"; printf '%s' "$now" | diff - tests/safety/expected.txt; exit 1; fi
fi
