#include "modus/modus_util.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace {

// `IsModus2` and `DocumentKindFor` had their own cases here until backlog 491
// retired both. They pinned a `DocumentKind` the reader discarded -- including
// the `.xsde`-with-the-flag-off case, which asserted the value whose only
// correct use was to be ignored.

TEST(IsModusFilePathTest, AcceptsBothModusExtensionsRegardlessOfCase) {
  EXPECT_TRUE(IsModusFilePath("scheme.sde"));
  EXPECT_TRUE(IsModusFilePath("scheme.xsde"));
  EXPECT_TRUE(IsModusFilePath("SCHEME.SDE"));
  EXPECT_TRUE(IsModusFilePath("Scheme.XsDe"));
}

TEST(IsModusFilePathTest, RejectsAnythingElse) {
  EXPECT_FALSE(IsModusFilePath("drawing.vds"));
  EXPECT_FALSE(IsModusFilePath("scheme"));
  EXPECT_FALSE(IsModusFilePath("scheme.sde.bak"));
  EXPECT_FALSE(IsModusFilePath(""));
}

}  // namespace
