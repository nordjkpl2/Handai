#!/bin/sh
# Builds the Windows release zip: handai/build/release/handainan-<version>-windows-x64.zip. Git Bash; clang, ninja and cmake on PATH.
set -e
root=$(cd "$(dirname "$0")/.." && pwd -W)
out=$root/handai/build/release
ver=$(sed -n 's/^project(handainan VERSION \([0-9.]*\).*/\1/p' "$root/handai/CMakeLists.txt")
name=handainan-$ver-windows-x64
cmake -S "$root/handai" -B "$out/hn" -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build "$out/hn"
cmake -S "$root/hn-kit/terminal-hn" -B "$out/terminal" -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release -DHN_PORTABLE=ON
cmake --build "$out/terminal"
rm -rf "${out:?}/$name" "$out/$name.zip"
mkdir -p "$out/$name/exemplos"
cp "$out/hn/hn.exe" "$out/terminal/hn-terminal.exe" "$root/LICENSE" "$root/hn-kit/LEIA-ME.txt" "$out/$name/"
# only the samples that build today: some show planned syntax
for f in "$root"/hn-test-suite/examples/*.hn; do
  if (cd "$root/hn-test-suite/examples" && "$out/hn/hn.exe" build "$f" -o "$out/sample.exe") >/dev/null 2>&1; then cp "$f" "$out/$name/exemplos/"; fi
done
rm -f "$out/sample.exe"
VSIX_OUT=$out/$name/handainan.vsix sh "$root/hn-kit/vscode-hn/install.sh"
cd "$out"
/c/Windows/System32/tar.exe --format zip -cf "$name.zip" "$name"
echo "$out/$name.zip"
