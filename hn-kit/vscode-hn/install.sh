#!/bin/sh
# Packs this folder as a .vsix and installs it in VSCodium (or $EDITOR_CLI, e.g. code). Windows, Git Bash.
# With VSIX_OUT=file.vsix it only writes that file.
set -e
src=$(cd "$(dirname "$0")" && pwd)
ver=$(sed -n 's/.*"version": *"\([^"]*\)".*/\1/p' "$src/package.json")
stage=$(mktemp -d)
mkdir "$stage/extension"
cp -r "$src/package.json" "$src/language-configuration.json" "$src/extension.js" "$src/symbols.js" "$src/icontheme.js" \
    "$src/icons" "$src/theme" "$src/syntaxes" "$src/README.md" "$stage/extension/"
cat > "$stage/extension.vsixmanifest" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="handainan" Version="$ver" Publisher="nordjkpl2"/>
    <DisplayName>Handainan</DisplayName>
    <Description xml:space="preserve">Highlighting, file icon, Go to Definition for .hn</Description>
  </Metadata>
  <Installation><InstallationTarget Id="Microsoft.VisualStudio.Code"/></Installation>
  <Dependencies/>
  <Assets><Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/></Assets>
</PackageManifest>
EOF
cat > "$stage/[Content_Types].xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension="json" ContentType="application/json"/>
  <Default Extension="svg" ContentType="image/svg+xml"/>
  <Default Extension="js" ContentType="application/javascript"/>
  <Default Extension="png" ContentType="image/png"/>
  <Default Extension="md" ContentType="text/markdown"/>
  <Default Extension="vsixmanifest" ContentType="text/xml"/>
</Types>
EOF
cd "$stage"
/c/Windows/System32/tar.exe --format zip -cf handainan.vsix extension.vsixmanifest "[Content_Types].xml" extension
if [ -n "$VSIX_OUT" ]; then cp handainan.vsix "$VSIX_OUT"
else "${EDITOR_CLI:-codium}" --install-extension handainan.vsix --force; fi
cd "$src"
rm -rf "$stage"
