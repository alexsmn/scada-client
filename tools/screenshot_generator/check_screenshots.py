#!/usr/bin/env python3
"""Structural check for the screenshot generator's output.

Runs `client_screenshot_generator` on the Qt offscreen platform into a
scratch directory, then verifies that every manifest-managed capture the
fixture lists was actually produced, and — where the fixture pins exact
dimensions — that the PNG matches them pixel-exact (offscreen renders at
DPR=1, so specs translate 1:1).

This is the cheap regression net for the docs pipeline: a capture that
silently disappears, or a view that renders at the wrong size, fails the
test suite instead of being discovered the next time someone refreshes the
web manual. Content-level checks (non-empty tables) live in the generator
itself.

It also fails a run in which two captures produced identical bytes, which
is one capture rendering another's picture under its own name. That shipped
for as long as the gallery has been tracked: graph-cursor.png and
limits-chart.png were two fixture rows differing only in `filename`, so
both plotted the one shared graph configuration and were the same file.
Nothing could see it — an image that renders is an image that passes, the
capture-review sheet only ever pairs a Qt capture against a web one, and
two captures of one capability are supposed to differ.

It reports its own **scope**, because it does not cover the gallery and a
clean run reads as though it does. The summary line carries a denominator, and
beneath it the rows this pass verified nothing about.

This used to be two ctests. A second one, `client_screenshot_check_themed`, ran
this same file under `--theme` over the manifest rows tagged `reshell-theme` --
the captures that existed only when the opt-in design-token theme was on. There
is no opt-in any more and no un-themed appearance to be the other half, so those
rows are ordinary `auto-view` / `auto-dialog` rows and one pass covers them all.
`--theme` survives only to render the check under `light` or `hc` instead of the
generator's default.

It also reports the **owed set**: manifest rows the docs pipeline manages
(`auto-*`) that no capture in this generator produces. That is the remaining
work of task 39, and it is reported rather than failed on — a non-zero count is
the backlog, not a regression. `--report-owed` prints it without running the
generator at all, so the backlog can cite a command instead of a number that
goes stale (it went stale twice; see task 374).

Registered as a ctest test by tools/screenshot_generator/CMakeLists.txt;
run manually with:

    python3 check_screenshots.py --generator <path-to-binary>
    python3 check_screenshots.py --report-owed      # no build needed
"""

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def png_dimensions(path: Path) -> tuple[int, int]:
    """Reads width/height from the PNG IHDR chunk (no image libs needed)."""
    with open(path, "rb") as f:
        header = f.read(24)
    if len(header) < 24 or header[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG")
    width, height = struct.unpack(">II", header[16:24])
    return width, height


def duplicate_renders(paths: list[Path]) -> list[list[Path]]:
    """Groups produced captures by content digest, returning the collisions.

    Byte equality is the whole test: two captures of one capability are
    meant to be different views of it, so an exact match is never a near
    miss to be tolerated — it is one spec rendering the other's picture.
    """
    by_digest: dict[str, list[Path]] = {}
    for path in paths:
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        by_digest.setdefault(digest, []).append(path)
    return [group for group in by_digest.values() if len(group) > 1]


# Captures with no words in them: their English render is their Russian one.
WORDLESS = {"workbench-activity-rail.png"}


def is_wordless_pair(group: list[Path], languages: set[str]) -> bool:
    """Whether `group` is one wordless capture rendered in two languages.

    Listed by name, because for any other capture the same picture in both
    languages means the English run did not translate it.
    """
    names = {path.name for path in group}
    return any(
        names == {base, themed_name(base, language)}
        for base in WORDLESS
        for language in languages
    )


def appearance_names(names: set[str], themes: list[str]) -> set[str]:
    """`names` as each of the gallery's appearances spells them."""
    return {themed_name(name, theme) for name in names for theme in themes}


def hardcoded_capture_filenames(source_dir: Path) -> set[str]:
    """PNG names written straight into the generator's C++ sources.

    Not every capture comes from screenshot_data.json: the standalone ones
    (`CaptureSettingsPanel`, `CaptureMoreMenu`, …) name their file in a
    `constexpr const char* kFilename` beside the test. A row rendered that way
    is not owed, and reading the manifest alone reports it as if it were —
    which is exactly how the count in task 39 was wrong about
    settings-dialog.png for months.
    """
    names: set[str] = set()
    for path in sorted(source_dir.glob("*.cpp")) + sorted(source_dir.glob("*.h")):
        text = path.read_text(encoding="utf-8", errors="replace")
        names.update(re.findall(r'"([\w.\-]+\.png)"', text))
    return names


# The appearance whose renders carry the bare filename from
# `screenshot_data.json`. Mirrors `kUnsuffixedTheme` in screenshot_output.cpp,
# and the two have to agree: that file decides what the generator WRITES and
# this one decides what is looked for. Dark is unsuffixed because dark is what
# the client starts in.
GALLERY_DEFAULT_THEME = "dark"


# Capture kinds the generator may deliberately SKIP rather than render, keyed by
# the gtest that owns them. A skipped capture writes nothing, so without this
# the check reads its absence as "not produced" and fails.
#
# The display capture is the one: since ADR 0013 phase 4 the client loads the
# schematic renderer at run time, a client configured without one is a
# supported state (it is what a stranger who cloned the public repository has),
# and `CaptureDisplay` skips rather than save a "no display runtime"
# placeholder over the tracked image (backlog 814). That commit meant this
# check to report the row as not rendered; it failed it instead, so the
# client's own suite was red in its default configuration.
#
# Deliberately a closed list: a skip of any other test is not an excuse for a
# missing capture, and a display capture that is ABSENT without its test having
# skipped is still an error.
SKIPPABLE_CAPTURE_TESTS = {
    "display": "ScreenshotGenerator.CaptureDisplay",
    "inspector-faceplate": "ScreenshotGenerator.CaptureInspectorFaceplate",
}


def skipped_tests(report: dict) -> dict[str, str]:
    """Maps `Suite.Test` to its skip reason, for every SKIPPED test in a gtest
    JSON report (`--gtest_output=json:`).

    gtest records the reason as `file:line` followed by the GTEST_SKIP()
    message; the location is dropped.
    """
    out: dict[str, str] = {}
    for suite in report.get("testsuites", []):
        for test in suite.get("testsuite", []):
            if test.get("result") != "SKIPPED":
                continue
            messages = [m.get("message", "") for m in test.get("skipped", [])]
            text = "\n".join(messages)
            reason = text.split("\n", 1)[1].strip() if "\n" in text else ""
            out[f"{test.get('classname')}.{test.get('name')}"] = reason
    return out


def skipped_captures(data: dict, skipped: dict[str, str]) -> dict[str, str]:
    """Maps each fixture capture whose owning test skipped to the reason."""
    out: dict[str, str] = {}
    for spec in data.get("screenshots", []):
        test = SKIPPABLE_CAPTURE_TESTS.get(spec.get("capture", ""))
        if test and test in skipped:
            out[spec["filename"]] = skipped[test] or "skipped"
    return out


def themed_name(filename: str, theme: str) -> str:
    """The gallery filename a spec renders to under `theme`, or in the language
    `theme` names (see `gallery_themes`).

    The Python twin of `ThemedOutputPath`. Kept deliberately small, and the
    generator's own unit tests are the ones that pin the rule.
    """
    if theme == GALLERY_DEFAULT_THEME:
        return filename
    stem, _, ext = filename.rpartition(".")
    return f"{stem}-{theme}.{ext}"


def gallery_themes(manifest: dict) -> list[str]:
    """The appearances the manifest says the gallery holds.

    Read from each row's `theme` field, so adding `hc` captures is a manifest
    change and not a code change here. Rows without one are the default
    appearance.

    DECLARED rather than inferred from the filename, which was tried first and
    is wrong: stripping a trailing `-<suffix>` and asking whether the remainder
    is a real capture reads `devices-create.png` -- the create-object menu over
    the Objects tree -- as a "create"-themed variant of `devices.png`, because
    both of those files genuinely exist. It then counts that row as producible
    and stops reporting it as owed, which is the failure that matters: a
    capture nobody renders silently leaves the owed list.

    A row's `language` counts as one more appearance. The English captures are
    rendered by a run of their own (`--lang en`) and carry its name as their
    suffix, exactly as a theme's do.
    """
    themes = {GALLERY_DEFAULT_THEME}
    for entry in manifest["images"]:
        if entry["tag"].startswith("auto-") and entry.get("theme"):
            themes.add(entry["theme"])
        if entry["tag"].startswith("auto-") and entry.get("language"):
            themes.add(entry["language"])
    return sorted(themes)


def appearance_option(manifest: dict, theme: str) -> str:
    """The generator's option for one of `gallery_themes`."""
    languages = {e.get("language") for e in manifest["images"]}
    return f"--lang={theme}" if theme in languages else f"--theme={theme}"


def owed_captures(
    manifest: dict, data: dict, source_dir: Path
) -> dict[str, list[str]]:
    """Manifest-managed rows no capture in this generator produces, by tag.

    "Managed" is the `auto-*` prefix, the same predicate the existence check
    below and validate_image_manifest.py use.
    """
    rendered = {
        spec["filename"]
        for key in ("screenshots", "dialogs")
        for spec in data.get(key, [])
    } | hardcoded_capture_filenames(source_dir)

    # A themed variant is produced by the same spec under another `--theme`,
    # so it is owed only when its base capture is.
    producible = {
        themed_name(name, theme)
        for name in rendered
        for theme in gallery_themes(manifest)
    }

    owed: dict[str, list[str]] = {}
    for entry in manifest["images"]:
        if not entry["tag"].startswith("auto-"):
            continue
        if entry["file"] in producible:
            continue
        owed.setdefault(entry["tag"], []).append(entry["file"])
    return {tag: sorted(files) for tag, files in sorted(owed.items())}


def print_owed(owed: dict[str, list[str]]) -> None:
    total = sum(len(files) for files in owed.values())
    print(f"{total} manifest-managed capture(s) owed by the generator")
    for tag, files in owed.items():
        print(f"  {tag} ({len(files)}): {', '.join(files)}")


def unchecked_captures(
    manifest: dict, data: dict, source_dir: Path, checked: set[str]
) -> dict[str, list[str]]:
    """Manifest rows this pass verified nothing about, by why.

    A clean run says "N captures checked, 0 error(s)" and reads as a verdict on
    the gallery. It is not: this pass compares against the fixture's own specs,
    and two disjoint sets sit outside that without anything saying so.

    - `owed` -- no capture in the generator produces them. Reported already,
      and not a regression (task 39's remaining work).
    - `produced-unchecked` -- rendered from a filename hardcoded in the
      generator's C++ rather than named in screenshot_data.json. The generator
      writes them, and the existence check below covers that, but there is no
      spec to compare dimensions against.
    """
    rendered_by_fixture = {
        spec["filename"]
        for key in ("screenshots", "dialogs")
        for spec in data.get(key, [])
    }
    themes = gallery_themes(manifest)
    rendered_by_fixture = appearance_names(rendered_by_fixture, themes)
    hardcoded = appearance_names(
        hardcoded_capture_filenames(source_dir), themes
    )

    out: dict[str, list[str]] = {}
    for entry in manifest["images"]:
        tag = entry["tag"]
        name = entry["file"]
        if not tag.startswith("auto-"):
            continue
        if name in checked:
            continue
        if name in rendered_by_fixture or name not in hardcoded:
            # Owed, or a fixture spec that failed to appear -- both already
            # reported, as the owed set and as an error respectively.
            continue
        out.setdefault("produced-unchecked", []).append(name)
    return {kind: sorted(files) for kind, files in sorted(out.items())}


def print_skipped(skipped: list[tuple[str, str]]) -> None:
    """Reports the captures the generator deliberately skipped. Never an error:
    see SKIPPABLE_CAPTURE_TESTS."""
    if not skipped:
        return
    print(f"{len(skipped)} capture(s) skipped by the generator, not rendered")
    reasons: dict[str, list[str]] = {}
    for filename, reason in skipped:
        reasons.setdefault(reason, []).append(filename)
    for reason, files in reasons.items():
        print(f"  {', '.join(files)}")
        first = reason.splitlines()[0] if reason else "skipped"
        print(f"    {first}")


def print_unchecked(unchecked: dict[str, list[str]]) -> None:
    """Says what a clean run is *not* evidence about."""
    explanation = {
        "produced-unchecked": (
            "produced from a filename hardcoded in the generator's C++, so "
            "their existence is checked but no fixture spec exists to check "
            "their dimensions against"
        ),
    }
    for kind, files in unchecked.items():
        print(f"  {kind} ({len(files)}) -- {explanation[kind]}:")
        print(f"    {', '.join(files)}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    here = Path(__file__).resolve().parent
    parser.add_argument(
        "--generator",
        type=Path,
        help="client_screenshot_generator binary (not needed with "
        "--report-owed)",
    )
    parser.add_argument(
        "--data", type=Path, default=here / "screenshot_data.json"
    )
    parser.add_argument(
        "--image-manifest",
        type=Path,
        default=here / ".." / ".." / "screenshots" / "image_manifest.json",
    )
    parser.add_argument(
        "--report-owed",
        action="store_true",
        help="Print the owed set and exit, without running the generator",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=None,
        help="Render directory (default: a fresh temp dir)",
    )
    parser.add_argument(
        "--theme",
        default=None,
        help="Render under this appearance (dark|light|hc) instead of the "
        "generator's default.",
    )
    args = parser.parse_args()

    data = json.loads(args.data.read_text(encoding="utf-8"))
    manifest = json.loads(args.image_manifest.read_text(encoding="utf-8"))
    owed = owed_captures(manifest, data, Path(__file__).resolve().parent)

    if args.report_owed:
        print_owed(owed)
        return 0

    if args.generator is None:
        parser.error("--generator is required unless --report-owed is given")

    out_dir = args.out or Path(tempfile.mkdtemp(prefix="screenshot-check-"))
    out_dir.mkdir(parents=True, exist_ok=True)

    env = dict(os.environ)
    env["QT_QPA_PLATFORM"] = "offscreen"

    # One generator run per appearance the gallery holds. A single run can only
    # ever produce one of them -- the theme decides what the generator writes,
    # so checking the light rows against a dark run reports every one of them
    # as "not produced", which is what this did before the gallery grew a
    # second appearance.
    themes = [args.theme] if args.theme else gallery_themes(manifest)

    # Each run's gtest report, read for the captures it skipped. Kept out of
    # `out_dir`, which may be the tracked gallery, and fresh per invocation so
    # a previous run's skip can never excuse this run's missing file.
    report_dir = Path(tempfile.mkdtemp(prefix="screenshot-check-gtest-"))
    skipped_by_theme: dict[str, dict[str, str]] = {}

    for theme in themes:
        report_path = report_dir / f"{theme}.json"
        command = [
            str(args.generator),
            f"--out={out_dir}",
            f"--image-manifest={args.image_manifest}",
            f"--data={args.data}",
            appearance_option(manifest, theme),
            f"--gtest_output=json:{report_path}",
        ]

        try:
            result = subprocess.run(
                command,
                env=env,
                cwd=args.generator.parent,
                timeout=240,
            )
        except subprocess.TimeoutExpired:
            print(
                f"error: generator timed out after 240s rendering {theme}",
                file=sys.stderr,
            )
            return 1
        if result.returncode != 0:
            print(
                f"error: generator exited with {result.returncode} "
                f"rendering {theme}",
                file=sys.stderr,
            )
            return 1
        try:
            report = json.loads(report_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            # No report means no evidence of a skip, so nothing is excused.
            report = {}
        skipped_by_theme[theme] = skipped_captures(data, skipped_tests(report))

    managed = {
        e["file"] for e in manifest["images"] if e["tag"].startswith("auto-")
    }

    # Dimensions are enforced for view captures only: SaveScreenshot hard-
    # resizes the widget, so spec dims are exact on every platform. Dialogs
    # size to their layout minimums, which vary with platform font metrics
    # (the login dialog is 403px wide on Windows, 475px on macOS), so for
    # them only existence is checked.
    #
    # A `frame` capture joins the dialogs, and for the same reason rather than
    # as an exemption for convenience: keeping the chrome means the widget
    # cannot be hard-resized. A QDockWidget draws its title bar and buttons
    # only while it is docked, so detaching it to make the size stick is
    # exactly what would lose the frame the capture exists for; its height is
    # then the dock AREA's, set by the main window's layout and the platform's
    # font metrics (`files.png` renders 320x478 against a spec of 320x400).
    #
    # **`window` is layout-bound too, and a `--only` run will tell you it is
    # not.** A main window laid out with its menu bar, rail, docks and status
    # strip has a minimumSizeHint, and resize() is clamped to it — so
    # `favorites.png` came out exactly 1100x620 rendered alone and 1195x620 in
    # a full sweep, where more of the shell is built. The spec dims stay
    # meaningful as a REQUEST (they choose the aspect and the rough size); they
    # are not a postcondition for anything that keeps its chrome.
    #
    # **And on Linux and Windows nothing is dimension-checked, only
    # produced.** "Exact on
    # every platform" held for the two platforms the gallery is rendered on,
    # macOS and Windows; the client's Linux CI leg, the first to run this,
    # found four view captures whose minimum size under Linux fonts exceeds
    # the spec -- `users.png` 767x302 against 740x302, `device-diagnostics.png`
    # 333x660 against 320x660 (scada-client run 36323051134). The gallery is
    # never rendered on Linux, so the spec sizes are not its contract there;
    # it still has to produce every capture, which is what catches a crash or
    # a capture gone missing.
    #
    # **Windows is exempt for the same reason.** The client's Windows CI leg,
    # the first Windows run of this check, rendered `settings.png` and its
    # light twin at 898x573 against the spec's 948x572 (scada-client run
    # 40430054943). That is Windows' fonts, not the screen: the same capture on
    # macOS under an 800x600 screen keeps its 948 width. The tracked gallery
    # is rendered on macOS, and Windows is needed only for the hand-captured
    # Modus images, which no capture produces, so the spec sizes are macOS's
    # contract.
    def exact_dims_for(spec: dict) -> bool:
        if sys.platform.startswith(("linux", "win32")):
            return False
        return not spec.get("frame") or spec["frame"] == "none"

    specs = [(s, exact_dims_for(s)) for s in data.get("screenshots", [])] + [
        (s, False) for s in data.get("dialogs", [])
    ]
    errors = []
    skipped: list[tuple[str, str]] = []
    produced = []
    checked_names: set[str] = set()
    for spec, exact_dims in specs:
        base_filename = spec["filename"]
        for theme in themes:
            filename = themed_name(base_filename, theme)
            if filename not in managed:
                continue
            path = out_dir / filename
            if not path.is_file():
                reason = skipped_by_theme.get(theme, {}).get(base_filename)
                if reason is not None:
                    skipped.append((filename, reason))
                else:
                    errors.append(f"{filename}: not produced")
                continue
            checked_names.add(filename)
            produced.append(path)
            # A window grabbed at its natural size is as wide as its labels.
            width = spec.get(f"width_{theme}", spec.get("width"))
            height = spec.get("height")
            if exact_dims and width and height:
                actual = png_dimensions(path)
                if actual != (width, height):
                    # The spec's dimensions are the theme-independent part:
                    # SaveScreenshot hard-resizes the widget, so a themed
                    # render that differs in SIZE is a defect rather than an
                    # appearance difference.
                    errors.append(
                        f"{filename}: {actual[0]}x{actual[1]}, spec says "
                        f"{width}x{height}"
                    )

    # A managed row whose filename lives in the C++ rather than in the fixture
    # is checked for existence, which is the whole point for those: several are
    # standalone panel captures with no spec at all, and three of them were once
    # rendered by nothing, which no dimension check could ever have said. Rows
    # nothing produces are the owed set, reported rather than failed on.
    hardcoded_names = appearance_names(
        hardcoded_capture_filenames(Path(__file__).resolve().parent), themes
    )
    for filename in sorted((managed & hardcoded_names) - checked_names):
        path = out_dir / filename
        if not path.is_file():
            errors.append(f"{filename}: not produced")
            continue
        checked_names.add(filename)
        produced.append(path)

    languages = {e["language"] for e in manifest["images"] if e.get("language")}
    for group in duplicate_renders(produced):
        if is_wordless_pair(group, languages):
            continue
        names = ", ".join(sorted(p.name for p in group))
        errors.append(
            f"identical bytes, so one of them renders the other's picture: "
            f"{names}"
        )

    for error in errors:
        print(f"error: {error}", file=sys.stderr)

    # The denominator is the point: "39 captures checked, 0 error(s)" reads as
    # a verdict on the gallery, and this pass covers well under half of it.
    checked = len(checked_names)
    print(
        f"{checked} of {len(managed)} manifest-managed captures checked in "
        f"{out_dir}, {len(errors)} error(s)"
    )
    unchecked = unchecked_captures(
        manifest, data, Path(__file__).resolve().parent, checked_names
    )
    if unchecked or owed or skipped:
        print("what this run is not evidence about:")
    print_skipped(skipped)
    # Reported, never failed on: the owed set is the remaining work of task 39,
    # so a non-zero count is the backlog rather than a regression.
    print_unchecked(unchecked)
    print_owed(owed)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
