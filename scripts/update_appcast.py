#!/usr/bin/env python3
"""Write the feed the macOS updater reads from this fork's GitHub releases.

Upstream builds its feed on a server. Here it is a plain file on the update-feed branch, made
from the release-metadata.json that scripts/release_metadata.sh leaves on every release.

Usage: update_appcast.py <releases.json> <metadata-dir> <appcast.xml>

<releases.json> is GitHub's release list, and <metadata-dir> holds <tag>.json for each release
that has metadata. Releases without any predate the updater and are left out.
"""

import json
import sys
from datetime import datetime
from email.utils import format_datetime
from pathlib import Path
from xml.etree import ElementTree

SPARKLE = "http://www.andymatuschak.org/xml-namespaces/sparkle"


def build_appcast(releases, metadata, minimum_system="10.15"):
    ElementTree.register_namespace("sparkle", SPARKLE)
    rss = ElementTree.Element("rss", version="2.0")
    channel = ElementTree.SubElement(rss, "channel")
    ElementTree.SubElement(channel, "title").text = "OrcaSlicer"

    for release in releases:
        tag = release["tag_name"]
        if release["draft"] or tag not in metadata:
            continue
        mac = metadata[tag]["platforms"]["macos"]
        url = next(a["browser_download_url"] for a in release["assets"] if a["name"] == mac["asset"])

        def add(name, text):
            ElementTree.SubElement(item, name).text = text

        item = ElementTree.SubElement(channel, "item")
        version = tag.removeprefix("v")
        add("title", version)
        add("pubDate", format_datetime(datetime.fromisoformat(release["published_at"].replace("Z", "+00:00"))))
        add(f"{{{SPARKLE}}}version", mac["bundleVersion"])
        add(f"{{{SPARKLE}}}shortVersionString", version)
        add(f"{{{SPARKLE}}}minimumSystemVersion", minimum_system)
        add(f"{{{SPARKLE}}}releaseNotesLink", release["html_url"])
        if release["prerelease"]:
            add(f"{{{SPARKLE}}}channel", "prerelease")
        ElementTree.SubElement(item, "enclosure", {
            "url": url,
            "length": str(mac["length"]),
            "type": "application/octet-stream",
            f"{{{SPARKLE}}}edSignature": mac["edSignature"],
        })

    ElementTree.indent(rss)
    return ElementTree.tostring(rss, encoding="unicode", xml_declaration=True) + "\n"


def main():
    releases_file, metadata_dir, output = map(Path, sys.argv[1:])
    metadata = {path.stem: json.loads(path.read_text()) for path in metadata_dir.glob("*.json")}
    output.write_text(build_appcast(json.loads(releases_file.read_text()), metadata))


if __name__ == "__main__":
    main()
