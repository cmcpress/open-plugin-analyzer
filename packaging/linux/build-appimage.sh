#!/usr/bin/env bash
set -euo pipefail
dist="$1"
output="$2"
mkdir -p "$output"
output="$(realpath "$output")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/AppDir/usr"
cp -a "$dist/." "$work/AppDir/usr/"
cp packaging/linux/AppRun "$work/AppDir/AppRun"
chmod +x "$work/AppDir/AppRun"
cp packaging/linux/OpenPluginAnalyzer.desktop packaging/linux/OpenPluginAnalyzer.svg "$work/AppDir/"
ln -s OpenPluginAnalyzer.svg "$work/AppDir/.DirIcon"
# Pin the upstream tools and verify their published release asset hashes.
curl -fL --retry 3 https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage -o "$work/appimagetool"
curl -fL --retry 3 https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 -o "$work/runtime"
printf '%s  %s\n' ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 "$work/appimagetool" | sha256sum -c -
printf '%s  %s\n' 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d "$work/runtime" | sha256sum -c -
chmod +x "$work/appimagetool"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$work/appimagetool" --runtime-file "$work/runtime" "$work/AppDir" "$output/OpenPluginAnalyzer-linux-x86_64.AppImage"
chmod +x "$output/OpenPluginAnalyzer-linux-x86_64.AppImage"
