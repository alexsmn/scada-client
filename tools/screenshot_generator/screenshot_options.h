#pragma once

#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>

struct ScreenshotOptions {
  std::filesystem::path output_dir;
  std::filesystem::path image_manifest;
  // Fixture to render from (`--data`). Empty means the search in
  // `GetDataFilePath()`, which resolves the source tree's own
  // `screenshot_data.json`. Naming one lets a run drive an edited copy without
  // writing to the fixture other sessions share.
  std::filesystem::path data_file;
  std::unordered_set<std::string> only_filenames;
  // The design-token appearance to render captures under: "dark" (the
  // default), "light" or "hc". Every capture renders under one — there is no
  // un-themed appearance (see docs/client/ux/ and client/CLAUDE.md).
  std::string theme = "dark";
  // Language of the interface and the fixture's data: "ru" (the default) or
  // "en". An English run renders `<name>-en.png` for the English manual.
  std::string language = "ru";
};

// Parses `args` (the command line without argv[0]) into an options struct.
//
// The error names every option it does not recognise. That
// is deliberate and is the whole point of the function: the parser accepted and
// silently discarded unknown flags until 2026-08-29, so `--data=<copy>` — a
// flag that did not exist — looked like it worked and rendered the tracked
// fixture instead, and the run that was meant to prove something proved the
// opposite (backlog 631). A missing `--out`
// is an error too.
//
// `--gtest_*` is passed through untouched: this binary's `main` comes from
// gtest, which parses those itself, and they arrive here because the args are
// read from the process rather than from the argv gtest has already stripped.
std::expected<ScreenshotOptions, std::string> ParseScreenshotOptions(
    std::span<const std::string> args);

// Reads the options of this process, once. Ends it, with the reason on stderr,
// when they are wrong.
void InitScreenshotOptions();
const ScreenshotOptions& GetScreenshotOptions();
bool ShouldCaptureScreenshot(std::string_view filename);

// Makes this run render `filenames` only, as `--only` would. For a run whose
// share of the gallery comes from the image manifest, which this file does not
// read.
void LimitScreenshotsTo(std::unordered_set<std::string> filenames);
