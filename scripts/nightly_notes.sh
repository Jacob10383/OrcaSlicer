#!/usr/bin/env bash
# Prints a nightly's release notes.
#
# Usage: nightly_notes.sh <tag> <package-dir>
set -euo pipefail

version=${1#v}
packages=$2
base=${version%%-*}

cat <<NOTES
Nightly build of OrcaSlicer ${base%.0} with CFS support for K2 printers on [my custom firmware](https://github.com/Jacob10383/k2-plus-custom-firmware).

- Sync filaments from your CFS slots
- Choose which slot each filament prints from when you send a print
- Set a heat soak when you send a print

**Opening it the first time:** Windows and macOS may warn you because the app isn't signed.
- **Windows:** click More info, then Run anyway.
- **macOS:** try to open it once, then go to System Settings > Privacy & Security and click Open Anyway.

**Updates:** this version can install new nightlies from inside the app on Windows and macOS.

## Downloads

| Platform | File |
| --- | --- |
NOTES

while IFS='|' read -r label file; do
    [[ -e $packages/$file ]] || { echo "Missing from $packages: $file" >&2; exit 1; }
    echo "| $label | [$file](https://github.com/$GH_REPO/releases/download/v$version/$file) |"
done <<FILES
Windows installer (x64)|OrcaSlicer_Windows_Installer_V${version}_x64.exe
Windows installer (ARM64)|OrcaSlicer_Windows_Installer_V${version}_arm64.exe
Windows portable (x64)|OrcaSlicer_Windows_V${version}_x64_portable.zip
Windows portable (ARM64)|OrcaSlicer_Windows_V${version}_arm64_portable.zip
macOS (Apple Silicon and Intel)|OrcaSlicer_Mac_universal_V${version}.dmg
Linux AppImage (x86_64)|OrcaSlicer_Linux_AppImage_Ubuntu2404_V${version}.AppImage
Linux AppImage (aarch64)|OrcaSlicer_Linux_AppImage_Ubuntu2404_aarch64_V${version}.AppImage
Linux Flatpak (x86_64)|OrcaSlicer-Linux-flatpak_V${version}_x86_64.flatpak
Linux Flatpak (aarch64)|OrcaSlicer-Linux-flatpak_V${version}_aarch64.flatpak
FILES
