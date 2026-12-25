#!/usr/bin/env bash
# Seals a macOS app with an ad-hoc signature. This fork has no Developer ID certificate, and
# without a seal macOS reports a downloaded copy as damaged.
#
# codesign --deep cannot sign the bundled Python runtime, so every Mach-O file is signed on its
# own, deepest first because signing a framework seals the helpers inside it, and the app last.
#
# Usage: adhoc_sign_app.sh <app>
set -euo pipefail

app=$1
find "$app" -type f -print0 | xargs -0 file --no-pad --mime-type -- |
    sed -n 's|: application/x-mach-binary$||p' | grep -v ' (for architecture ' |
    awk -F/ '{ print NF "\t" $0 }' | sort -rn | cut -f2- | tr '\n' '\0' | xargs -0 codesign --force --sign -
# Its helper Autoupdate is as deep as its own binary, so it can be signed after the seal over it.
sparkle="$app/Contents/Frameworks/Sparkle.framework"
if [ -d "$sparkle" ]; then codesign --force --sign - "$sparkle"; fi
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
