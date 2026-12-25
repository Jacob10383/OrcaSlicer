import unittest
from xml.etree import ElementTree

from update_appcast import SPARKLE, build_appcast


def release(tag, prerelease=False, draft=False):
    dmg = f"OrcaSlicer_Mac_universal_V{tag[1:]}.dmg"
    return {
        "tag_name": tag, "prerelease": prerelease, "draft": draft, "published_at": "2026-12-24T10:00:00Z",
        "html_url": f"https://example.invalid/{tag}",
        "assets": [{"name": "other.zip", "browser_download_url": "https://example.invalid/other.zip"},
                   {"name": dmg, "browser_download_url": f"https://example.invalid/{dmg}"}],
    }


def metadata(tag, build):
    return {"platforms": {"macos": {"asset": f"OrcaSlicer_Mac_universal_V{tag[1:]}.dmg", "bundleVersion": build,
                                    "length": 7, "edSignature": "sig=="}}}


class UpdateAppcastTest(unittest.TestCase):
    def items(self, releases, tags):
        feed = build_appcast(releases, {tag: metadata(tag, build) for tag, build in tags.items()})
        return ElementTree.fromstring(feed.split("\n", 1)[1]).findall("./channel/item")

    def test_nightly_is_on_the_prerelease_channel_and_a_stable_is_not(self):
        nightly, stable = self.items([release("v2.6.0-JacobeanNightly2", prerelease=True), release("v2.6.0-Jacobean")],
                                     {"v2.6.0-JacobeanNightly2": "20", "v2.6.0-Jacobean": "10"})
        self.assertEqual(nightly.findtext(f"{{{SPARKLE}}}channel"), "prerelease")
        self.assertIsNone(stable.find(f"{{{SPARKLE}}}channel"))
        self.assertEqual(nightly.findtext(f"{{{SPARKLE}}}version"), "20")
        self.assertEqual(nightly.findtext(f"{{{SPARKLE}}}shortVersionString"), "2.6.0-JacobeanNightly2")
        enclosure = nightly.find("enclosure")
        self.assertEqual(enclosure.get("url"),
                         "https://example.invalid/OrcaSlicer_Mac_universal_V2.6.0-JacobeanNightly2.dmg")
        self.assertEqual(enclosure.get("length"), "7")
        self.assertEqual(enclosure.get(f"{{{SPARKLE}}}edSignature"), "sig==")

    def test_drafts_and_releases_without_metadata_are_left_out(self):
        self.assertEqual(self.items([release("v2.6.0-Jacobean", draft=True), release("v2.5.4-Jacobean")],
                                    {"v2.6.0-Jacobean": "10"}), [])


if __name__ == "__main__":
    unittest.main()
