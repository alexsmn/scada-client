#pragma once

#include <filesystem>

// `IsModus2` and `DocumentKindFor` lived here until backlog 491. They turned
// the «Use Modus runtime renderer» profile flag and a window definition's
// `Options/version` into a `DocumentKind`, which the reader then ignored: SDE
// and XSDE are unrelated encodings, so only the file extension can choose
// between them, and it always did. The flag therefore decided nothing, and
// the one case where it carried information -- an `.xsde` display with the
// flag off -- was the one it got wrong.

// True for the two Modus document extensions, case-insensitively.
bool IsModusFilePath(const std::filesystem::path& path);
