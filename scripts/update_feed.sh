#!/usr/bin/env bash
# Rebuilds the feed the macOS updater reads from every published release, and pushes it to the
# update-feed branch. Needs GH_TOKEN and GH_REPO, and a checkout that can push.
set -euo pipefail

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/metadata"
gh api "repos/$GH_REPO/releases?per_page=100" > "$work/releases.json"
jq -r '.[] | select(any(.assets[]; .name == "release-metadata.json")) | .tag_name' "$work/releases.json" |
    while read -r tag; do gh release download "$tag" -p release-metadata.json -O "$work/metadata/$tag.json"; done
python3 "$(dirname "${BASH_SOURCE[0]}")/update_appcast.py" "$work/releases.json" "$work/metadata" "$work/appcast.xml"

# One commit without history: only the current feed is ever read.
blob=$(git hash-object -w "$work/appcast.xml")
tree=$(printf '100644 blob %s\tappcast.xml\n' "$blob" | git mktree)
commit=$(git -c user.name='github-actions[bot]' -c user.email='41898282+github-actions[bot]@users.noreply.github.com' \
    commit-tree "$tree" -m "Update the feed")
git push -f origin "$commit:refs/heads/update-feed"
