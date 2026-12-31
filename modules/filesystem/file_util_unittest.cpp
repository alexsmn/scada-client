#include "filesystem/file_util.h"

#include "base/client_paths.h"
#include "base/test/scoped_path_override.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>

#if defined(_WIN32)
#include <cwctype>
#include <string>
#endif

namespace {

using std::filesystem::path;

TEST(ResolveDisplayHyperlinkTest,
     ARelativeHyperlinkResolvesAgainstTheDisplaysDirectory) {
  const auto result =
      ResolveDisplayHyperlink("target.sde", "schemes/current.sde");

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, path{"schemes/target.sde"});
}

TEST(ResolveDisplayHyperlinkTest, ADirectoryTraversalIsNormalisedAndKept) {
  const auto result =
      ResolveDisplayHyperlink("../other/target.sde", "schemes/current.sde");

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, path{"other/target.sde"});
}

// The traversal above stays inside the public directory. One that escapes it is
// not addressable as a public path, and opening the same-named file that
// happens to sit in the public root — which is what the old collapse did — is
// the behaviour this rejects.
TEST(ResolveDisplayHyperlinkTest,
     AHyperlinkEscapingThePublicDirectoryIsRejected) {
  EXPECT_FALSE(ResolveDisplayHyperlink("../../secrets/target.sde",
                                       "schemes/current.sde"));

  EXPECT_FALSE(ResolveDisplayHyperlink("../target.sde", "current.sde"));
}

TEST(ResolveDisplayHyperlinkTest, ASiblingHyperlinkKeepsAMultiLevelDirectory) {
  const auto result =
      ResolveDisplayHyperlink("sub/target.sde", "a/b/current.sde");

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, path{"a/b/sub/target.sde"});
}

TEST(ResolveDisplayHyperlinkTest, AnAbsoluteHyperlinkIsOfThePublicDirectory) {
  scada::base::ScopedPathOverride public_dir{client::DIR_PUBLIC};
  const path inside = GetPublicFilePath("a/target.sde");
  const path outside =
      GetPublicFilePath("").parent_path().parent_path() / "target.sde";

  EXPECT_EQ(ResolveDisplayHyperlink(inside, "current.sde"),
            path{"a/target.sde"});
  // Nor is a file of the same name in the public directory opened for it.
  EXPECT_FALSE(ResolveDisplayHyperlink(outside, "current.sde"));
}

TEST(ResolveDisplayHyperlinkTest, ADriveIsNoFolderOfThePublicDirectory) {
  EXPECT_FALSE(ResolveDisplayHyperlink("Q:/pages/a.vds", "city/current.vds"));
  EXPECT_FALSE(ResolveDisplayHyperlink("Q:a.vds", "city/current.vds"));
}

#if defined(_WIN32)
TEST(ResolveDisplayHyperlinkTest, ARootedHyperlinkIsRejected) {
  EXPECT_FALSE(ResolveDisplayHyperlink("/temp/a.sde", "current.sde"));
  EXPECT_FALSE(ResolveDisplayHyperlink("C:a.sde", "current.sde"));
  EXPECT_FALSE(ResolveDisplayHyperlink("//server/share", "current.sde"));
  EXPECT_FALSE(ResolveDisplayHyperlink("a/../D:secret.sde", "current.sde"));
}

TEST(ResolveDisplayHyperlinkTest, ThePublicDirectoryIsNamedInAnyCase) {
  scada::base::ScopedPathOverride public_dir{client::DIR_PUBLIC};
  std::wstring upper = GetPublicFilePath("a.sde").wstring();
  for (wchar_t& c : upper)
    c = std::towupper(c);

  EXPECT_EQ(ResolveDisplayHyperlink(upper, "current.sde"), path{"A.SDE"});
}
#endif

}  // namespace
