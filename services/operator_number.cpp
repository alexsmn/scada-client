#include "services/operator_number.h"

#include <charconv>
#include <string>

std::optional<double> ParseOperatorNumber(std::u16string_view text) {
  while (!text.empty() && (text.front() == u' ' || text.front() == u'\t'))
    text.remove_prefix(1);
  while (!text.empty() && (text.back() == u' ' || text.back() == u'\t'))
    text.remove_suffix(1);
  if (text.empty())
    return std::nullopt;

  std::string ascii;
  ascii.reserve(text.size());
  for (char16_t c : text) {
    if (c > 0x7f)
      return std::nullopt;
    ascii += c == u',' ? '.' : static_cast<char>(c);
  }
  // from_chars rejects a leading '+', which an operator may well type.
  std::string_view digits = ascii;
  if (digits.starts_with('+'))
    digits.remove_prefix(1);

  double value = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), value);
  if (error != std::errc{} || end != digits.data() + digits.size())
    return std::nullopt;
  return value;
}
