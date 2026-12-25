#!/usr/bin/env bash
# Signs what the updaters install: writes <installer>.sig beside every Windows installer in a folder
# and release-metadata.json for its macOS DMG. Needs macOS, as Sparkle's signing tool does.
#
# Usage: sign_updates.sh <package-dir> <ed-key-file>
set -euo pipefail

packages=$1
key_file=$2
scripts=$(dirname "${BASH_SOURCE[0]}")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Installed copies refuse updates signed with any other key, and nothing else would show the
# mistake before their users have to reinstall by hand. macOS's own openssl has no Ed25519.
(printf '302e020100300506032b657004220420' | xxd -r -p; base64 -d < "$key_file") > "$work/key.der"
public_key=$("$(brew --prefix openssl@3)/bin/openssl" pkey -inform DER -in "$work/key.der" -pubout -outform DER | tail -c 32 | base64)
grep -qF "ORCA_SPARKLE_PUBLIC_KEY: $public_key" "$scripts/../.github/workflows/build_orca.yml" ||
    { echo "The signing key does not match the public key the builds carry." >&2; exit 1; }

export SPARKLE_APPCAST_CACHE=$work/sparkle
mkdir "$work/dmg"
cp "$packages"/OrcaSlicer_Mac_universal_*.dmg "$work/dmg/"
"$scripts/release_metadata.sh" "$work/dmg" "$packages/release-metadata.json" "$key_file"
for installer in "$packages"/*Windows_Installer*.exe; do
    "$SPARKLE_APPCAST_CACHE/bin/sign_update" -p -f "$key_file" "$installer" > "$installer.sig"
done
