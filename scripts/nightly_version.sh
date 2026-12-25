#!/usr/bin/env bash
# Turns the 2.6.0-Jacobean of version.inc into 2.6.0-JacobeanNightly<number>. The number has to be
# in the build, because the updater compares the running version with the released ones.
#
# Usage: nightly_version.sh <number>
set -euo pipefail

version_inc="$(dirname "${BASH_SOURCE[0]}")/../version.inc"
sed -i.bak -E "s/(SoftFever_VERSION \"[0-9.]+-Jacobean)\"/\1Nightly$1\"/" "$version_inc"
rm "$version_inc.bak"
grep "SoftFever_VERSION \".*Nightly$1\"" "$version_inc"
