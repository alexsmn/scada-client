#include "screenshot_options.h"

#include <gtest/gtest.h>

#include <expected>
#include <string>
#include <vector>

namespace {

// The generator accepted any flag and silently discarded the ones it did not
// know, so `--data=<copy>` — which did not exist as an option — looked like it
// worked and rendered the tracked fixture instead (backlog 631). These cases
// fail against that parser: every unknown-option case passed it.

std::expected<ScreenshotOptions, std::string> TryParse(
    std::vector<std::string> args) {
  return ParseScreenshotOptions(args);
}

// The options of arguments that are right.
ScreenshotOptions Parse(std::vector<std::string> args) {
  const auto options = TryParse(std::move(args));
  EXPECT_TRUE(options) << options.error_or("");
  return options.value_or(ScreenshotOptions{});
}

TEST(ScreenshotOptionsTest, RejectsAnUnknownOption) {
  EXPECT_FALSE(TryParse({"--out=/tmp/x", "--this-flag-does-not-exist=1"}));
}

TEST(ScreenshotOptionsTest, NamesTheUnknownOptionItRejected) {
  const auto options = TryParse({"--out=/tmp/x", "--typo-flag=1"});
  ASSERT_FALSE(options);
  EXPECT_NE(options.error().find("--typo-flag"), std::string::npos)
      << "diagnostic must name the offending option: " << options.error();
}

TEST(ScreenshotOptionsTest, RejectsAMisspeltKnownOption) {
  // The shape that actually bites: one character off a real flag.
  EXPECT_FALSE(TryParse({"--out=/tmp/x", "--imagemanifest=/tmp/m.json"}));
}

TEST(ScreenshotOptionsTest, PassesGtestFlagsThrough) {
  // This binary's main() comes from gtest, which parses these itself; they
  // reach the parser because the args are read from the process rather than
  // from the argv gtest has already stripped.
  const ScreenshotOptions options =
      Parse({"--gtest_filter=Foo.Bar", "--gtest_also_run_disabled_tests",
             "--out=/tmp/x"});
  EXPECT_EQ(options.output_dir, "/tmp/x");
}

TEST(ScreenshotOptionsTest, ReadsTheFixturePathFromData) {
  const ScreenshotOptions options =
      Parse({"--out=/tmp/x", "--data=/tmp/fixture.json"});
  EXPECT_EQ(options.data_file, "/tmp/fixture.json");
}

TEST(ScreenshotOptionsTest, LeavesTheFixturePathEmptyWithoutData) {
  // Empty is what makes GetDataFilePath fall back to its own search.
  EXPECT_TRUE(Parse({"--out=/tmp/x"}).data_file.empty());
}

TEST(ScreenshotOptionsTest, StillParsesEveryKnownOption) {
  const ScreenshotOptions options = Parse({
      "--out=/tmp/out",
      "--image-manifest=/tmp/manifest.json",
      "--data=/tmp/fixture.json",
      "--only=a.png,b.png",
      "--theme=dark",
  });
  EXPECT_EQ(options.output_dir, "/tmp/out");
  EXPECT_EQ(options.image_manifest, "/tmp/manifest.json");
  EXPECT_EQ(options.data_file, "/tmp/fixture.json");
  EXPECT_EQ(options.theme, "dark");
  EXPECT_EQ(options.only_filenames,
            (std::unordered_set<std::string>{"a.png", "b.png"}));
}

TEST(ScreenshotOptionsTest, RendersRussianUnlessToldOtherwise) {
  EXPECT_EQ(Parse({"--out=/tmp/x"}).language, "ru");
  EXPECT_EQ(Parse({"--out=/tmp/x", "--lang=en"}).language, "en");
}

TEST(ScreenshotOptionsTest, RejectsALanguageWithoutAFixture) {
  EXPECT_FALSE(TryParse({"--out=/tmp/x", "--lang=de"}));
}

TEST(ScreenshotOptionsTest, StillRequiresAnOutputDirectory) {
  EXPECT_FALSE(TryParse({"--theme=dark"}));
}

TEST(ScreenshotOptionsTest, RejectsAnOptionWithoutItsValue) {
  EXPECT_FALSE(TryParse({"--out"}));
}

}  // namespace
