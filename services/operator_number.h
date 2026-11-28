#pragma once

#include <optional>
#include <string_view>

// Parses a number the operator typed. Accepts either a decimal point or a
// decimal comma, so «12,5» typed on a Russian keyboard — or shown by the client
// in the Russian interface and left as it was — is the same value as «12.5»
// (backlog 912); surrounding spaces are ignored. Returns nullopt for anything
// else, including a trailing unit or a second separator.
std::optional<double> ParseOperatorNumber(std::u16string_view text);
