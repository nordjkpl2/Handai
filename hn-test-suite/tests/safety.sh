#!/bin/sh
# What hn and rustc each say about the same bugs (tests/safety/NAME.hn and NAME.rs; ok_* are correct programs).
# Usage: tests/safety.sh [--check]   rustc is taken from $RUSTC or the PATH; without it only the hn column is filled.
# --check: fail unless hn says what tests/safety/expected.txt records (no rustc needed).
# JOBS=n sets how many files run at once (default: 6 per core).
cd "$(dirname "$0")/.." || exit 1
# temp files and test exes inside the repo, which Windows Defender skips; the first script removes them on exit
if [ -z "$HN_TMP" ]; then HN_TMP=$(pwd -W 2>/dev/null || pwd)/.tmp/$$; mkdir -p "$HN_TMP"; trap 'rm -rf "$HN_TMP"' EXIT; fi
export HN_TMP TMPDIR="$HN_TMP" TMP="$HN_TMP" TEMP="$HN_TMP"
HN=../handai/build/hn.exe; [ -x "$HN" ] || HN=../handai/build/hn
RUSTC=${RUSTC:-$(command -v rustc)}

# one file, run in parallel by the parent below: prints `NAME hn-answer rust-answer`
if [ "$1" = --one ]; then
  f=$3; name=$(basename "$f" .hn); tmp=$(mktemp -d)
  msg=$($HN "$f" -o "$tmp/o.c" 2>&1)
  if echo "$msg" | grep -q ': error:'; then ours=error
  elif echo "$msg" | grep -q ': warning:'; then ours=warning
  else ours=silent; fi
  rust=-
  if [ -n "$RUSTC" ] && [ "$2" != --check ]; then
    if "$RUSTC" --edition 2021 --emit=metadata -A warnings -o "$tmp/o.rmeta" "tests/safety/$name.rs" 2>"$tmp/rs"; then rust=accepted
    else rust="error $(grep -o 'E[0-9][0-9][0-9][0-9]' "$tmp/rs" | head -1)"; fi
  fi
  rm -rf "$tmp"
  echo "$name $ours $rust"; exit 0
fi

res=$(ls tests/safety/*.hn | xargs -P "${JOBS:-$(($(nproc) * 6))}" -n 1 sh tests/safety.sh --one "$1" | LC_ALL=C sort)
if [ "$1" = --check ]; then
  now=$(echo "$res" | cut -d' ' -f1,2)
  if [ "$now" = "$(tr -d '\015' < tests/safety/expected.txt)" ]; then echo "ok   tests/safety"
  else echo "FAIL tests/safety: hn's answers changed"; echo "$now" | diff - tests/safety/expected.txt; exit 1; fi
else
  echo "$res" | while read -r name ours rust; do printf '%-26s hn: %-8s rust: %s\n' "$name" "$ours" "$rust"; done
fi
