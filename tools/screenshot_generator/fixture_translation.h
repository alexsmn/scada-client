#pragma once

#include <boost/json/value.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

class AddressSpaceImpl;

namespace scada::screenshot_generator {

// The words of the capture fixture in another language.
//
// The fixture is one Russian plant: `screenshot_data.json`, the type names of
// `ScadaTestAddressSpace` and a few literals in the captures. The English
// manual shows the same plant, so its wording is a table from each Russian
// string to its English one (`screenshot_data.en.json`) rather than a second
// fixture that could drift from the first in its numbers and structure.
//
// A default-constructed translation is the identity, which is what a Russian
// run uses.
class FixtureTranslation {
 public:
  // Reads the table. Returns false when `path` is not a JSON object of strings.
  bool Load(const std::filesystem::path& path);

  bool empty() const { return table_.empty(); }

  // `text` in the target language, or `text` itself when the table lacks it. A
  // Russian text that a loaded table lacks is named on stderr: it is about to
  // appear in an English capture.
  std::string InLanguage(std::string_view text) const;
  std::u16string InLanguage(std::u16string_view text) const;

  // Translates every string value of the fixture in place. Object keys, `id`
  // values and node ids stay: they are addresses, and a file's id is its path.
  void TranslateJson(boost::json::value& value) const;

  // Translates every node's display name, and the localized text its value
  // carries (the names of an enumeration, a yes/no pair).
  void TranslateNodes(AddressSpaceImpl& address_space) const;

 private:
  std::unordered_map<std::string, std::string> table_;
};

// Whether `text` contains a Cyrillic letter.
bool HasCyrillic(std::string_view text);

// The translation of this run, loaded with the fixture.
FixtureTranslation& GetFixtureTranslation();

// A capture's own Russian literal in the language of this run.
std::u16string FixtureText(std::u16string_view text);

}  // namespace scada::screenshot_generator
