#pragma once

#include <filesystem>
#include <optional>

std::filesystem::path GetPublicFilePath(const std::filesystem::path& path);
std::filesystem::path FullFilePathToPublic(const std::filesystem::path& path);

// Resolves a hyperlink taken from a display into a public-relative path.
// `current_display_path` is the public-relative path of the display holding the
// hyperlink, so a relative `hyperlink_path` resolves against its directory.
// Returns nullopt when the target lies outside the public directory, which is
// not addressable and must not be opened.
std::optional<std::filesystem::path> ResolveDisplayHyperlink(
    const std::filesystem::path& hyperlink_path,
    const std::filesystem::path& current_display_path);
