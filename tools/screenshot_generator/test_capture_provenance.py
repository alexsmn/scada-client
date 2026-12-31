#!/usr/bin/env python3
"""Tests for capture_provenance.py (task 434).

Runs in milliseconds and needs no build, no Qt and no generator binary: every
case builds its own manifest and image files in a temp dir. The git-dependent
paths are exercised against a real throwaway repository rather than a mock,
because the behaviour under test *is* what git reports: a record that a rebase
must not move (task 817), and a fake would only assert that it was called.
"""

import argparse
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import capture_provenance as cp


def write_image(directory: Path, name: str, content: bytes) -> Path:
    path = directory / name
    path.write_bytes(content)
    return path


def sha(content: bytes) -> str:
    return hashlib.sha256(content).hexdigest()


def manifest_with(*rows: dict) -> dict:
    return {"images": list(rows)}


class GeneratorOwnership(unittest.TestCase):
    def test_auto_tags_are_owned(self):
        for tag in ("auto-view", "auto-dialog", "auto-menu"):
            self.assertTrue(cp.is_generator_owned(tag), tag)

    def test_hand_captured_tags_are_not(self):
        # A hand-captured image has no source to record, so stamping
        # one would invent provenance rather than record it.
        for tag in ("manual-diagram", "manual-os", "manual-annotated"):
            self.assertFalse(cp.is_generator_owned(tag), tag)


class Stamping(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)
        self.provenance = {"tree": "abc1234", "platform": "windows", "dirty": False}

    def test_stamps_a_generated_image_that_has_no_provenance(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        self.assertEqual(cp.stamp(m, self.dir, self.provenance, ["a.png"]), ["a.png"])
        self.assertEqual(
            m["images"][0]["captured"],
            {**self.provenance, "sha256": sha(b"one")},
        )

    def test_leaves_an_unchanged_image_alone(self):
        # The older source is still the one that produced those bytes;
        # restamping would claim a freshness this render did not establish.
        write_image(self.dir, "a.png", b"one")
        old = {"tree": "old0000", "platform": "macos", "dirty": False,
               "sha256": sha(b"one")}
        m = manifest_with({"file": "a.png", "tag": "auto-view", "captured": dict(old)})
        self.assertEqual(cp.stamp(m, self.dir, self.provenance, ["a.png"]), [])
        self.assertEqual(m["images"][0]["captured"], old)

    def test_restamps_an_image_whose_bytes_changed(self):
        write_image(self.dir, "a.png", b"two")
        m = manifest_with({
            "file": "a.png", "tag": "auto-view",
            "captured": {"tree": "old0000", "platform": "macos",
                         "dirty": False, "sha256": sha(b"one")},
        })
        self.assertEqual(cp.stamp(m, self.dir, self.provenance, ["a.png"]), ["a.png"])
        self.assertEqual(m["images"][0]["captured"]["tree"], "abc1234")
        self.assertEqual(m["images"][0]["captured"]["sha256"], sha(b"two"))

    def test_a_clean_run_replaces_a_record_that_names_no_source(self):
        # A dirty capture is reproducible from nothing, and a row stamped with
        # a commit predates the hash. The same bytes from a clean tree do have
        # a source.
        write_image(self.dir, "a.png", b"one")
        for old in ({"tree": "old0000", "dirty": True}, {"commit": "old0000"}):
            m = manifest_with({"file": "a.png", "tag": "auto-view",
                               "captured": {**old, "sha256": sha(b"one")}})
            self.assertEqual(
                cp.stamp(m, self.dir, self.provenance, ["a.png"]), ["a.png"])

    def test_a_dirty_run_is_no_better_than_the_dirty_record_it_meets(self):
        write_image(self.dir, "a.png", b"one")
        old = {"tree": "old0000", "dirty": True, "sha256": sha(b"one")}
        m = manifest_with({"file": "a.png", "tag": "auto-view",
                           "captured": dict(old)})
        self.assertEqual(cp.stamp(
            m, self.dir, {**self.provenance, "dirty": True}, ["a.png"]), [])
        self.assertEqual(m["images"][0]["captured"], old)

    def test_never_stamps_a_hand_captured_image(self):
        write_image(self.dir, "hand.png", b"x")
        m = manifest_with({"file": "hand.png", "tag": "manual-diagram"})
        self.assertEqual(
            cp.stamp(m, self.dir, self.provenance, ["hand.png"]), [])
        self.assertNotIn("captured", m["images"][0])

    def test_skips_a_row_whose_file_is_not_on_disk(self):
        # Published-elsewhere and not-yet-rendered rows are normal; they are
        # not a reason to fail or to invent a digest.
        m = manifest_with({"file": "absent.png", "tag": "auto-view"})
        self.assertEqual(
            cp.stamp(m, self.dir, self.provenance, ["absent.png"]), [])
        self.assertNotIn("captured", m["images"][0])


class StampsOnlyWhatTheRunRendered(unittest.TestCase):
    """The tasks 642 and 816 gate.

    Every case in `Stamping` above hands `stamp()` a one-row manifest, so
    "restamp what moved" and "restamp what I rendered" agree on all of them --
    which is exactly why the suite was green while the defect was live. The
    reproduction needs two rows where the run produced one.
    """

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)
        self.provenance = {"tree": "abc1234", "platform": "macos", "dirty": False}

    def test_a_row_this_run_did_not_render_keeps_its_own_provenance(self):
        # The reported failure: a partial render in a checkout where some other
        # capture is modified -- a peer's uncommitted re-render, or leftovers
        # from an earlier pass. Its digest differs from its record, so the old
        # code stamped this run's commit onto an image this run never touched.
        write_image(self.dir, "mine.png", b"fresh")
        write_image(self.dir, "peers.png", b"somebody elses render")
        old = {"tree": "old0000", "platform": "macos", "dirty": False,
               "sha256": sha(b"the bytes that were stamped")}
        m = manifest_with(
            {"file": "mine.png", "tag": "auto-view"},
            {"file": "peers.png", "tag": "auto-view", "captured": dict(old)},
        )
        self.assertEqual(
            cp.stamp(m, self.dir, self.provenance, ["mine.png"]), ["mine.png"])
        self.assertEqual(m["images"][1]["captured"], old)

    def test_an_unrendered_row_with_no_record_is_not_backfilled(self):
        # The other half, dormant today only because every generated row on
        # disk happens to be stamped: `None != digest` is true for every
        # unstamped image, so a row added to the manifest before its first
        # render was one partial `--stamp` away from a manufactured baseline.
        write_image(self.dir, "mine.png", b"fresh")
        write_image(self.dir, "never-rendered.png", b"placed by hand")
        m = manifest_with(
            {"file": "mine.png", "tag": "auto-view"},
            {"file": "never-rendered.png", "tag": "auto-view"},
        )
        cp.stamp(m, self.dir, self.provenance, ["mine.png"])
        self.assertNotIn("captured", m["images"][1])

    def test_a_rendered_row_with_no_record_does_get_its_first_one(self):
        # Not a backfill, and the distinction is the whole correctness of the
        # function: this run is what made those bytes.
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        self.assertEqual(
            cp.stamp(m, self.dir, self.provenance, ["a.png"]), ["a.png"])
        self.assertEqual(m["images"][0]["captured"]["tree"], "abc1234")

    def test_a_rendered_row_whose_bytes_are_identical_keeps_the_older_source(self):
        # That source did produce those bytes; restamping would claim a
        # freshness this render did not establish.
        write_image(self.dir, "a.png", b"one")
        old = {"tree": "old0000", "platform": "macos", "dirty": False,
               "sha256": sha(b"one")}
        m = manifest_with({"file": "a.png", "tag": "auto-view",
                           "captured": dict(old)})
        self.assertEqual(cp.stamp(m, self.dir, self.provenance, ["a.png"]), [])
        self.assertEqual(m["images"][0]["captured"], old)

    def test_stamping_nothing_is_a_no_op_not_a_whole_gallery(self):
        write_image(self.dir, "a.png", b"changed")
        write_image(self.dir, "b.png", b"changed too")
        m = manifest_with(
            {"file": "a.png", "tag": "auto-view"},
            {"file": "b.png", "tag": "auto-view"},
        )
        self.assertEqual(cp.stamp(m, self.dir, self.provenance, []), [])
        self.assertNotIn("captured", m["images"][0])
        self.assertNotIn("captured", m["images"][1])

    def test_being_told_nothing_at_all_raises_rather_than_guessing(self):
        # Loud in both directions: defaulting to "everything" restores the
        # defect, defaulting to "nothing" silently stops recording provenance.
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        with self.assertRaises(TypeError):
            cp.stamp(m, self.dir, self.provenance, None)
        self.assertNotIn("captured", m["images"][0])


class Reporting(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)

    def test_unstamped_image_reads_as_unknown_not_as_fresh(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        lines = cp.report(m, self.dir)
        self.assertEqual(len(lines), 1)
        self.assertIn("provenance unknown", lines[0])

    def test_changed_bytes_make_a_recorded_source_stale(self):
        # The defect the entry is about: the image moved and nothing said so.
        write_image(self.dir, "a.png", b"changed")
        m = manifest_with({
            "file": "a.png", "tag": "auto-view",
            "captured": {"tree": "abc1234", "platform": "macos",
                         "dirty": False, "sha256": sha(b"one")},
        })
        lines = cp.report(m, self.dir)
        self.assertEqual(len(lines), 1)
        self.assertIn("STALE", lines[0])
        self.assertIn("abc1234", lines[0])

    def test_a_dirty_capture_is_reported_even_when_its_digest_matches(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({
            "file": "a.png", "tag": "auto-view",
            "captured": {"tree": "abc1234", "platform": "macos",
                         "dirty": True, "sha256": sha(b"one")},
        })
        lines = cp.report(m, self.dir)
        self.assertEqual(len(lines), 1)
        self.assertIn("dirty tree", lines[0])

    def test_a_row_stamped_with_a_commit_has_no_source(self):
        # The shape before task 817, which a branch cut earlier may still land.
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view",
                           "captured": {"commit": "abc1234", "dirty": False,
                                        "sha256": sha(b"one")}})
        self.assertIn("provenance unknown", cp.report(m, self.dir)[0])

    def test_the_summary_counts_what_the_current_source_rendered(self):
        m = manifest_with(row("a.png", "dark", {"tree": "now"}),
                          row("b.png", "dark", {"tree": "old", "last_rendered": "now"}),
                          row("c.png", "dark", {"tree": "old"}))
        self.assertTrue(cp.current_source_summary(m, "now").startswith("2 of 3 "))

    def test_a_clean_verifiable_capture_reports_nothing(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({
            "file": "a.png", "tag": "auto-view",
            "captured": {"tree": "abc1234", "platform": "macos",
                         "dirty": False, "sha256": sha(b"one")},
        })
        self.assertEqual(cp.report(m, self.dir), [])

    def test_hand_captured_images_are_not_reported(self):
        write_image(self.dir, "hand.png", b"x")
        m = manifest_with({"file": "hand.png", "tag": "manual-os"})
        self.assertEqual(cp.report(m, self.dir), [])

    def test_platform_summary_counts_unknown_separately(self):
        write_image(self.dir, "a.png", b"one")
        write_image(self.dir, "b.png", b"two")
        write_image(self.dir, "c.png", b"three")
        m = manifest_with(
            {"file": "a.png", "tag": "auto-view",
             "captured": {"tree": "c", "platform": "macos", "dirty": False,
                          "sha256": sha(b"one")}},
            {"file": "b.png", "tag": "auto-view",
             "captured": {"tree": "c", "platform": "windows", "dirty": False,
                          "sha256": sha(b"two")}},
            {"file": "c.png", "tag": "auto-view"},
        )
        self.assertEqual(
            cp.platform_summary(m, self.dir),
            ["  macos: 1", "  unknown: 1", "  windows: 1"],
        )


class SayingWhatTheRunRendered(unittest.TestCase):
    """The three ways a caller answers, and the refusal when it does not."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)

    def _args(self, **kw):
        defaults = {"produced": None, "produced_from": None, "produced_since": None}
        return argparse.Namespace(**{**defaults, **kw})

    def test_explicit_names_are_taken_as_given(self):
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        self.assertEqual(
            cp.resolve_produced(self._args(produced=["a.png"]), m, self.dir),
            {"a.png"})

    def test_a_path_is_reduced_to_the_basename_the_manifest_keys_on(self):
        # A caller echoing what it wrote has the full path, and the manifest
        # has the bare filename.
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        self.assertEqual(
            cp.resolve_produced(
                self._args(produced=["client/screenshots/a.png"]), m, self.dir),
            {"a.png"})

    def test_a_list_file_ignores_blanks_and_comments(self):
        listing = self.dir / "produced.txt"
        listing.write_text("# rendered by this pass\na.png\n\nb.png\n")
        self.assertEqual(cp.read_produced_list(listing), {"a.png", "b.png"})

    def test_a_json_array_is_accepted_too(self):
        # The shape web's capture-report.json already writes, so a port of
        # that record needs no second reader.
        listing = self.dir / "produced.json"
        listing.write_text('["a.png", "b.png"]')
        self.assertEqual(cp.read_produced_list(listing), {"a.png", "b.png"})

    def test_a_json_object_is_read_from_its_produced_key(self):
        listing = self.dir / "capture-report.json"
        listing.write_text('{"produced": ["a.png"], "skipped": ["b.png"]}')
        self.assertEqual(cp.read_produced_list(listing), {"a.png"})

    def test_saying_nothing_raises_rather_than_defaulting(self):
        m = manifest_with({"file": "a.png", "tag": "auto-view"})
        with self.assertRaises(TypeError):
            cp.resolve_produced(self._args(), m, self.dir)

    def test_produced_since_takes_what_the_pass_rewrote_and_leaves_the_rest(self):
        write_image(self.dir, "before.png", b"older")
        marker = self.dir / "marker"
        marker.write_bytes(b"")
        # Push the untouched image firmly behind the marker rather than
        # relying on the filesystem's timestamp granularity to separate them.
        import os
        old = marker.stat().st_mtime - 60
        os.utime(self.dir / "before.png", (old, old))
        write_image(self.dir, "after.png", b"rendered by this pass")
        m = manifest_with(
            {"file": "before.png", "tag": "auto-view"},
            {"file": "after.png", "tag": "auto-view"},
        )
        self.assertEqual(
            cp.produced_since(self.dir, m, marker), {"after.png"})

    def test_produced_since_never_reaches_a_hand_captured_row(self):
        write_image(self.dir, "hand.png", b"x")
        marker = self.dir / "marker"
        marker.write_bytes(b"")
        import os
        old = marker.stat().st_mtime - 60
        os.utime(marker, (old, old))
        m = manifest_with({"file": "hand.png", "tag": "manual-diagram"})
        self.assertEqual(cp.produced_since(self.dir, m, marker), set())


class GitInteraction(unittest.TestCase):
    """The ancestor and dirty checks, against a real throwaway repository."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.repo = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)
        run = lambda *a: subprocess.run(("git", *a), cwd=self.repo, check=True,
                                        capture_output=True)
        run("init", "-q", "-b", "main")
        run("config", "user.email", "t@example.com")
        run("config", "user.name", "t")
        (self.repo / "client").mkdir()
        (self.repo / "client" / "f.txt").write_text("one")
        run("add", "-A")
        run("commit", "-qm", "one")
        self.first = cp.render_tree(self.repo)

    def _git(self, *args: str) -> None:
        subprocess.run(("git", *args), cwd=self.repo, check=True,
                       capture_output=True)

    def _commit(self, rel: str, text: str) -> str:
        path = self.repo / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        self._git("add", "-A")
        self._git("commit", "-qm", text)
        return cp.render_tree(self.repo, self.repo / "client" / "screenshots")

    def test_a_rebase_does_not_move_the_hash(self):
        # Task 817: a capture is stamped, then its branch is rebased and landed.
        self._git("checkout", "-q", "-b", "side")
        stamped = self._commit("client/f.txt", "side")
        commit = cp.git(self.repo, "rev-parse", "HEAD")
        self._git("checkout", "-q", "main")
        self._commit("docs/other.md", "landed meanwhile")
        self._git("checkout", "-q", "side")
        self._git("rebase", "-q", "main")
        self.assertNotEqual(cp.git(self.repo, "rev-parse", "HEAD"), commit)
        self.assertEqual(cp.render_tree(self.repo), stamped)

    def test_a_source_change_moves_the_hash_and_undoing_it_restores_it(self):
        self.assertNotEqual(self._commit("client/f.txt", "two"), self.first)
        self.assertEqual(self._commit("client/f.txt", "one"), self.first)

    def test_the_gallery_is_not_part_of_the_hash(self):
        self.assertEqual(
            self._commit("client/screenshots/a.png", "bytes"), self.first)
        self.assertNotEqual(
            self._commit("client/screenshots_other.cpp", "x"), self.first)

    def test_the_published_client_is_hashed_whole(self):
        # Its top level is the client itself, which has a core/ of its own.
        self._git("rm", "-rq", "client")
        self._commit("core/core_module.cpp", "x")
        first = self._commit("app/f.cpp", "one")
        second = self._commit("app/f.cpp", "two")
        self.assertNotEqual(first, second)
        gallery = self.repo / "screenshots"
        before = cp.render_tree(self.repo, gallery)
        self._commit("screenshots/a.png", "bytes")
        self.assertEqual(cp.render_tree(self.repo, gallery), before)
        (gallery / "a.png").write_text("rendered again")
        self.assertFalse(cp.render_paths_dirty(self.repo, gallery))
        (self.repo / "app/f.cpp").write_text("edited")
        self.assertTrue(cp.render_paths_dirty(self.repo, gallery))

    def test_dirt_under_a_render_path_is_dirty(self):
        (self.repo / "client" / "f.txt").write_text("modified")
        self.assertTrue(cp.render_paths_dirty(self.repo))

    def test_dirt_outside_the_render_paths_is_not(self):
        # The shared checkout always has unrelated edits in flight; treating
        # those as dirt would mark every capture unreproducible and the flag
        # would carry no information.
        (self.repo / "unrelated.md").write_text("x")
        subprocess.run(("git", "add", "-A"), cwd=self.repo, check=True,
                       capture_output=True)
        self.assertFalse(cp.render_paths_dirty(self.repo))

    def test_a_clean_tree_is_not_dirty(self):
        self.assertFalse(cp.render_paths_dirty(self.repo))

    def test_the_gallery_it_writes_does_not_count_as_dirt(self):
        # The regression this pins: the gallery lives under `client/`, which is
        # a render path, so the act of regenerating dirtied the tree the flag
        # was asking about. render_paths_dirty() could not return False during
        # a stamp, and all 150 stamped rows read "dirty": true as a result --
        # which also meant report() returned on the dirty branch and never ran
        # its "not in this history" check for any image.
        gallery = self.repo / "client" / "screenshots"
        gallery.mkdir(parents=True, exist_ok=True)
        (gallery / "devices.png").write_bytes(b"rendered")
        self.assertFalse(cp.render_paths_dirty(self.repo, gallery))
        # Still dirty when the SOURCE moved, which is the case worth reporting.
        (self.repo / "client" / "f.txt").write_text("modified")
        self.assertTrue(cp.render_paths_dirty(self.repo, gallery))


class RecordingRenders(unittest.TestCase):
    """`last_rendered` answers what `captured.tree` deliberately does not."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.addCleanup(self._tmp.cleanup)

    def test_an_identical_rerender_records_the_render_but_keeps_the_source(self):
        # The whole reason the field exists (task 785): stamp() rightly keeps
        # the older source for unchanged bytes, which left no trace that the
        # image had been looked at again.
        write_image(self.dir, "a.png", b"one")
        old = {"tree": "old0000", "platform": "macos", "dirty": False,
               "sha256": sha(b"one")}
        m = manifest_with({"file": "a.png", "tag": "auto-view", "captured": dict(old)})
        provenance = {"tree": "new1111", "platform": "macos", "dirty": False}
        self.assertEqual(cp.stamp(m, self.dir, provenance, ["a.png"]), [])
        self.assertEqual(cp.record_renders(m, self.dir, "new1111", ["a.png"]), ["a.png"])
        self.assertEqual(m["images"][0]["captured"]["tree"], "old0000")
        self.assertEqual(m["images"][0]["captured"]["last_rendered"], "new1111")

    def test_a_row_the_run_did_not_render_is_untouched(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view",
                           "captured": {"tree": "old0000", "sha256": sha(b"one")}})
        self.assertEqual(cp.record_renders(m, self.dir, "new1111", []), [])
        self.assertNotIn("last_rendered", m["images"][0]["captured"])

    def test_recording_the_same_render_twice_changes_nothing(self):
        write_image(self.dir, "a.png", b"one")
        m = manifest_with({"file": "a.png", "tag": "auto-view",
                           "captured": {"tree": "c", "sha256": sha(b"one"),
                                        "last_rendered": "new1111"}})
        self.assertEqual(cp.record_renders(m, self.dir, "new1111", ["a.png"]), [])


def row(name: str, theme: str | None, captured: dict | None = None,
        tag: str = "auto-view") -> dict:
    r = {"file": name, "tag": tag}
    if theme:
        r["theme"] = theme
    if captured:
        r["captured"] = captured
    return r


class Pairing(unittest.TestCase):
    def test_pairs_on_the_declared_theme(self):
        pairs, orphans = cp.theme_pairs(manifest_with(
            row("a.png", "dark"), row("a-light.png", "light")))
        self.assertEqual([(d["file"], l["file"]) for d, l in pairs],
                         [("a.png", "a-light.png")])
        self.assertEqual(orphans, [])

    def test_a_name_that_looks_themed_is_not_a_sibling_without_the_field(self):
        # devices-create.png is a separate capture, not a "create"-themed
        # variant of devices.png; the filename only proposes a pair.
        pairs, orphans = cp.theme_pairs(manifest_with(
            row("a.png", "dark"), row("a-light.png", None)))
        self.assertEqual(pairs, [])
        self.assertEqual(orphans, ["a.png: dark capture with no light sibling"])

    def test_a_themed_capture_with_no_light_sibling_is_an_orphan(self):
        # The publish-time gap 785 named: three dialogs got a light sibling on
        # 2026-09-19 only because the rows being copied happened to have one.
        _, orphans = cp.theme_pairs(manifest_with(row("a.png", "dark")))
        self.assertEqual(orphans, ["a.png: dark capture with no light sibling"])

    def test_a_light_render_with_no_base_is_an_orphan(self):
        _, orphans = cp.theme_pairs(manifest_with(row("a-light.png", "light")))
        self.assertEqual(orphans, ["a-light.png: light render with no themed base capture"])

    def test_rows_declaring_no_theme_are_neither_paired_nor_orphans(self):
        # The owed captures nothing renders yet.
        pairs, orphans = cp.theme_pairs(manifest_with(row("owed.png", None)))
        self.assertEqual((pairs, orphans), ([], []))

    def test_an_english_capture_needs_no_light_sibling(self):
        # It is a figure of the English manual, which has one appearance.
        _, orphans = cp.theme_pairs(manifest_with(
            {**row("a-en.png", "dark"), "language": "en"}))
        self.assertEqual(orphans, [])

    def test_hand_captured_rows_are_ignored(self):
        _, orphans = cp.theme_pairs(manifest_with(
            row("hand.png", "dark", tag="manual-os")))
        self.assertEqual(orphans, [])


class PairStaleness(unittest.TestCase):
    """Whether one source is recorded to have rendered both appearances."""

    def _check(self, dark: dict, light: dict, baseline: dict | None = None):
        m = manifest_with(row("a.png", "dark", dark), row("a-light.png", "light", light))
        return cp.check_pairs(m, "now", baseline)

    def test_dark_rerendered_after_a_source_change_leaves_light_behind(self):
        # The case the entry was filed about: the Explorer sort fix, the
        # fixture fix and V56 all landed dark-only.
        failures, _ = self._check({"tree": "now"}, {"tree": "old"})
        self.assertEqual(len(failures), 1)
        self.assertTrue(failures[0].startswith("a-light.png: "), failures)

    def test_both_directions_are_checked(self):
        failures, _ = self._check({"tree": "old"}, {"tree": "now"})
        self.assertEqual(len(failures), 1)
        self.assertTrue(failures[0].startswith("a.png: "), failures)

    def test_a_sibling_rerendered_identically_is_current(self):
        failures, _ = self._check({"tree": "now"},
                                  {"tree": "old", "last_rendered": "now"})
        self.assertEqual(failures, [])

    def test_a_pair_rerendered_together_is_in_step_whatever_changed_its_bytes(self):
        failures, _ = self._check({"tree": "a", "last_rendered": "c"},
                                  {"tree": "b", "last_rendered": "c"})
        self.assertEqual(failures, [])

    def test_a_pair_in_step_owes_nothing_when_the_source_moves_on(self):
        failures, _ = self._check({"tree": "old"}, {"tree": "old"})
        self.assertEqual(failures, [])

    def test_when_neither_is_current_both_owe_a_render(self):
        failures, _ = self._check({"tree": "a"}, {"tree": "b"})
        self.assertEqual(len(failures), 2, failures)

    def test_an_unstamped_sibling_fails_closed(self):
        failures, _ = self._check({"tree": "now"}, {})
        self.assertEqual(failures, ["a-light.png: has no recorded source"])

    def test_a_baselined_finding_is_a_note_not_a_failure(self):
        failures, notes = self._check({"tree": "now"}, {"tree": "old"},
                                      {"behind": {"a-light.png": "x"}})
        self.assertEqual(failures, [])
        self.assertEqual(len(notes), 1)

    def test_a_baseline_entry_that_no_longer_applies_fails(self):
        # Self-cleaning, like every other worklist in this tree: closing a gap
        # forces deleting its entry.
        failures, _ = self._check({"tree": "now"}, {"tree": "now"},
                                  {"behind": {"a-light.png": "x"}})
        self.assertEqual(len(failures), 1)
        self.assertIn("no longer behind", failures[0])


if __name__ == "__main__":
    unittest.main()
