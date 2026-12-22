import pathlib
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / ".github" / "scripts"))
from publish_appcast import updated_feed  # noqa: E402
from weasel_release import notes_for_version, version_from_tag  # noqa: E402


class WeaselReleaseVersionTest(unittest.TestCase):
    def test_stable_tags_map_to_windows_version(self):
        for tag in ("0.17.5", "v0.17.5"):
            self.assertEqual(version_from_tag(tag), ("0", "17", "5"))
        self.assertEqual(version_from_tag("65535.0.1"), ("65535", "0", "1"))

    def test_reject_nonstable_or_invalid_windows_versions(self):
        for tag in ("latest", "0.17", "0.17.5-rc1", "00.17.5", "65536.17.5", "1.0.0\n"):
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                version_from_tag(tag)

    def test_release_notes_isolate_exact_version(self):
        changelog = (
            '<a name="0.17.5"></a>\n## New\n\n'
            '<a name="0.17.4"></a>\n## Old\n'
        )
        self.assertEqual(notes_for_version(changelog, "0.17.5"), "## New\n")
        self.assertEqual(notes_for_version(changelog, "0.17.4"), "## Old\n")
        self.assertIn("weasel-0.17.6.0-installer.exe", notes_for_version(changelog, "0.17.6"))

    def test_published_appcast_tracks_exact_stable_asset_and_refuses_downgrade(self):
        source = b'<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle"><channel><title>Fixture</title><item><enclosure sparkle:version="0.17.7"/></item></channel></rss>'
        rec = {"tagName": "v0.17.8", "isDraft": False, "isPrerelease": False,
               "publishedAt": "2026-12-22T09:00:00Z",
               "assets": [{"name": "weasel-0.17.8.0-installer.exe", "size": 53628115}]}
        new = updated_feed(source, "Kulahala/weasel", "v0.17.8", rec)
        self.assertIn(b"v0.17.8/weasel-0.17.8.0-installer.exe", new)
        self.assertIn(b'length="53628115"', new)
        rec["tagName"] = "v0.17.7"
        rec["assets"][0]["name"] = "weasel-0.17.7.0-installer.exe"
        with self.assertRaises(ValueError):
            updated_feed(new, "Kulahala/weasel", "v0.17.7", rec)

    def test_cli_sets_same_version_for_both_builders(self):
        with tempfile.TemporaryDirectory() as directory:
            env_file = pathlib.Path(directory) / "env"
            notes = pathlib.Path(directory) / "notes.md"
            result = subprocess.run(
                [
                    sys.executable, str(ROOT / ".github/scripts/weasel_release.py"),
                    "v0.17.5", "--github-env", str(env_file), "--notes", str(notes),
                ],
                cwd=ROOT, check=True, capture_output=True, text=True,
            )
            self.assertEqual(result.stdout.strip(), "0.17.5")
            self.assertEqual(
                env_file.read_text(encoding="utf-8").splitlines(),
                ["VERSION_MAJOR=0", "VERSION_MINOR=17", "VERSION_PATCH=5",
                 "WEASEL_VERSION=0.17.5", "WEASEL_BUILD=0"],
            )
            self.assertTrue(notes.read_text(encoding="utf-8").strip())


if __name__ == "__main__":
    unittest.main()
