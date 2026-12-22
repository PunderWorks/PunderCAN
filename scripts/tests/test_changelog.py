#!/usr/bin/env python3
"""Tests for scripts/changelog.py (CHANGELOG.md parsing and the release check).
Run: python3 -m unittest discover -s scripts/tests"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import changelog  # noqa: E402

GOOD = """# Changelog

Intro text.

## [2.0.0](https://github.com/PunderWorks/PunderCAN/releases/tag/v2.0.0) - 2026-12-19

### Added
- Sequences.

```
## not a heading, it's in a code block
```

## 1.4.1 - 2026-09-19

### Fixed
- A thing.
"""


class ParseTest(unittest.TestCase):
    def test_reads_entries_in_order(self):
        entries = changelog.parse(GOOD)
        self.assertEqual([e.version for e in entries], ["2.0.0", "1.4.1"])
        self.assertEqual(entries[0].date, "2026-12-19")
        self.assertEqual(entries[1].date, "2026-09-19")

    def test_heading_in_code_fence_stays_in_the_body(self):
        body = changelog.notes(GOOD, "2.0.0")
        self.assertIn("## not a heading", body)
        self.assertTrue(body.startswith("### Added"))
        self.assertTrue(body.endswith("```"))

    def test_notes_accepts_a_tag(self):
        self.assertEqual(changelog.notes(GOOD, "v1.4.1"), "### Fixed\n- A thing.")

    def test_notes_for_a_missing_version_is_none(self):
        self.assertIsNone(changelog.notes(GOOD, "9.9.9"))

    def test_crlf(self):
        self.assertEqual(changelog.notes(GOOD.replace("\n", "\r\n"), "1.4.1"),
                         "### Fixed\n- A thing.")

    def test_a_stray_level_two_heading_is_an_error(self):
        with self.assertRaises(ValueError):
            changelog.parse("## [1.0.0] - 2026-01-01\n\nx\n\n## Notes\n")


class ProblemsTest(unittest.TestCase):
    def test_good_changelog_passes(self):
        self.assertEqual(changelog.problems(GOOD, "2.0.0"), [])

    def test_missing_entry_for_the_version(self):
        found = changelog.problems(GOOD, "2.0.1")
        self.assertEqual(len(found), 1)
        self.assertIn("no entry for 2.0.1", found[0])

    def test_entry_needs_a_date(self):
        text = "## [1.1.0](link)\n\n- x\n\n## 1.0.0 - 2026-01-01\n\n- y\n"
        found = changelog.problems(text, "1.1.0")
        self.assertEqual(len(found), 1)
        self.assertIn("needs a date", found[0])

    def test_bad_date(self):
        text = "## 1.1.0 - December 19\n\n- x\n"
        self.assertIn("needs a date", changelog.problems(text, "1.1.0")[0])

    def test_empty_entry(self):
        text = "## 1.1.0 - 2026-12-19\n\n## 1.0.0 - 2026-01-01\n\n- y\n"
        self.assertIn("has no notes", changelog.problems(text, "1.1.0")[0])

    def test_entries_newest_first(self):
        text = "## 1.0.0 - 2026-01-01\n\n- y\n\n## 1.1.0 - 2026-12-19\n\n- x\n"
        self.assertIn("newest first", changelog.problems(text, "1.1.0")[0])

    def test_duplicate_version(self):
        text = "## 1.1.0 - 2026-12-19\n\n- x\n\n## 1.1.0 - 2026-12-18\n\n- y\n"
        found = changelog.problems(text, "1.1.0")
        self.assertTrue(any("appears twice" in p for p in found))

    def test_unreleased_section_is_refused(self):
        for heading in ("## Unreleased", "## [Unreleased]", "## unreleased - 2026-12-19"):
            text = heading + "\n\n- x\n\n## 1.1.0 - 2026-12-19\n\n- y\n"
            found = changelog.problems(text, "1.1.0")
            self.assertEqual(len(found), 1, heading)
            self.assertIn("no 'Unreleased' section", found[0])

    def test_empty_unreleased_is_refused_too(self):
        found = changelog.problems("## Unreleased\n\n## 1.1.0 - 2026-12-19\n\n- x\n", "1.1.0")
        self.assertIn("no 'Unreleased' section", found[0])

    def test_unreleased_inside_a_code_fence_is_just_text(self):
        text = "## 1.1.0 - 2026-12-19\n\n```\n## Unreleased\n```\n"
        self.assertEqual(changelog.problems(text, "1.1.0"), [])

    def test_malformed_heading_is_reported_not_raised(self):
        found = changelog.problems("## Notes\n", "1.0.0")
        self.assertEqual(len(found), 1)
        self.assertIn("isn't a release heading", found[0])


class RepoChangelogTest(unittest.TestCase):
    """The real CHANGELOG.md passes the check CI runs."""

    def test_repo_changelog_has_an_entry_for_library_json(self):
        version = changelog.library_version()
        self.assertEqual(changelog.problems(changelog.read(), version), [])

    def test_every_tag_has_an_entry(self):
        """Backfilled from v0.1.0: an entry for every release so far."""
        versions = {e.version for e in changelog.parse(changelog.read())}
        for v in ("0.1.0", "0.2.0", "0.3.0", "0.3.1", "0.4.0", "0.5.0", "0.5.1",
                  "0.6.0", "0.7.0", "0.8.0", "0.8.1", "0.8.2", "0.9.0", "0.10.0",
                  "0.11.0"):
            self.assertIn(v, versions)


class LibraryVersionTest(unittest.TestCase):
    def _root(self, manifest):
        import tempfile
        root = tempfile.mkdtemp()
        with open(os.path.join(root, "library.json"), "w", encoding="utf-8") as f:
            f.write(manifest)
        return root

    def test_reads_library_json(self):
        self.assertEqual(changelog.library_version(self._root('{"version": "1.2.3"}')), "1.2.3")

    def test_a_missing_or_odd_version_is_an_error(self):
        for manifest in ('{}', '{"version": "1.2"}', '{"version": "v1.2.3"}'):
            with self.assertRaises(ValueError, msg=manifest):
                changelog.library_version(self._root(manifest))


class MainTest(unittest.TestCase):
    def _run(self, argv):
        import io
        from contextlib import redirect_stderr, redirect_stdout
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = changelog.main(argv)
        return code, out.getvalue(), err.getvalue()

    def test_notes_default_to_library_json(self):
        code, out, _ = self._run(["notes"])
        self.assertEqual(code, 0)
        self.assertEqual(out.strip(), changelog.notes(changelog.read(), changelog.library_version()))

    def test_notes_for_a_tag(self):
        code, out, _ = self._run(["notes", "v0.1.0"])
        self.assertEqual(code, 0)
        self.assertIn("### Added", out)

    def test_notes_for_a_missing_version(self):
        code, _, err = self._run(["notes", "9.9.9"])
        self.assertEqual(code, 1)
        self.assertIn("no entry for 9.9.9", err)

    def test_check_passes_on_the_repo(self):
        code, out, _ = self._run(["check"])
        self.assertEqual(code, 0)
        self.assertIn("has an entry for", out)

    def test_unknown_command(self):
        self.assertEqual(self._run(["frobnicate"])[0], 2)
        self.assertEqual(self._run([])[0], 2)


if __name__ == "__main__":
    unittest.main()
