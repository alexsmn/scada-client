#include "base/client_paths.h"

#include "common/test/scoped_temp_dir.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <optional>
#include <string>

#ifndef _WIN32

namespace client {
namespace {

// Points $HOME at a directory for the duration of a test.
class ScopedHome {
 public:
  explicit ScopedHome(const std::filesystem::path& home) {
    if (const char* original = std::getenv("HOME"))
      original_ = original;
    setenv("HOME", home.c_str(), /*overwrite=*/1);
  }
  ~ScopedHome() {
    if (original_)
      setenv("HOME", original_->c_str(), /*overwrite=*/1);
    else
      unsetenv("HOME");
  }

  ScopedHome(const ScopedHome&) = delete;
  ScopedHome& operator=(const ScopedHome&) = delete;

 private:
  std::optional<std::string> original_;
};

TEST(ClientPathsTest, PrivateDirectoryIsCreatedAndFoundAgain) {
  const scada::ScopedTempDir temp_dir;
  const ScopedHome home{temp_dir.path()};

  std::filesystem::path created;
  ASSERT_TRUE(PathProvider(DIR_PRIVATE, &created));
  EXPECT_TRUE(std::filesystem::is_directory(created));

  std::filesystem::path found;
  ASSERT_TRUE(PathProvider(DIR_PRIVATE, &found));
  EXPECT_EQ(found, created);
}

// A home that is a regular file stands for every directory that cannot be
// created: a read-only parent, a full disk.
TEST(ClientPathsTest, DirectoryThatCannotBeCreatedIsAnswered) {
  const scada::ScopedTempDir temp_dir;
  const std::filesystem::path file = temp_dir.path() / "file";
  std::ofstream{file} << "x";
  const ScopedHome home{file};

  for (const int key : {DIR_PRIVATE, DIR_PUBLIC, DIR_LOG}) {
    std::filesystem::path path;
    bool resolved = true;
    EXPECT_NO_THROW(resolved = PathProvider(key, &path)) << key;
    EXPECT_FALSE(resolved) << key;
  }
}

}  // namespace
}  // namespace client

#endif  // _WIN32
