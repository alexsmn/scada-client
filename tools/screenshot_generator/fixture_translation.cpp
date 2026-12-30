#include "fixture_translation.h"

#include "address_space/address_space_impl.h"
#include "address_space/node_utils.h"
#include "address_space/variable.h"
#include "base/boost_json_file.h"
#include "base/no_destructor.h"
#include "base/utf_convert.h"
#include "scada/localized_text.h"
#include "scada/variant.h"

#include <algorithm>
#include <iostream>
#include <tuple>
#include <vector>

namespace scada::screenshot_generator {

namespace {

// A file node's id is its percent-encoded path in the served folder.
constexpr std::string_view kFileNodeIdPrefix = "FILESYSTEM_FILE.";

}  // namespace

bool HasCyrillic(std::string_view text) {
  return std::ranges::any_of(
      UtfConvert<char16_t>(std::string{text}),
      [](char16_t c) { return c >= 0x400 && c < 0x500; });
}

bool FixtureTranslation::Load(const std::filesystem::path& path) {
  const auto json = ReadBoostJsonFromFile(path);
  if (!json || !json->is_object())
    return false;
  for (const auto& [source, target] : json->get_object()) {
    if (!target.is_string())
      return false;
    table_.emplace(source, target.get_string());
  }
  return true;
}

std::string FixtureTranslation::InLanguage(std::string_view text) const {
  const auto i = table_.find(std::string{text});
  if (i != table_.end())
    return i->second;
  if (!table_.empty() && HasCyrillic(text))
    std::cerr << "screenshot_data.en.json has no English for: " << text << '\n';
  return std::string{text};
}

std::u16string FixtureTranslation::InLanguage(std::u16string_view text) const {
  return UtfConvert<char16_t>(
      InLanguage(UtfConvert<char>(std::u16string{text})));
}

void FixtureTranslation::TranslateJson(boost::json::value& value) const {
  if (table_.empty())
    return;
  if (auto* text = value.if_string()) {
    if (!std::string_view{*text}.starts_with(kFileNodeIdPrefix))
      *text = InLanguage(std::string_view{*text});
  } else if (auto* array = value.if_array()) {
    for (auto& item : *array)
      TranslateJson(item);
  } else if (auto* object = value.if_object()) {
    for (auto& [key, member] : *object) {
      if (key != "id" && !key.starts_with('_'))
        TranslateJson(member);
    }
  }
}

void FixtureTranslation::TranslateNodes(AddressSpaceImpl& address_space) const {
  if (table_.empty())
    return;
  for (const auto& [node_id, node] : address_space.node_map()) {
    node->SetDisplayName(
        scada::LocalizedText{InLanguage(ToString16(node->GetDisplayName()))});

    auto* variable = AsVariable(node);
    if (!variable)
      continue;
    scada::DataValue data_value = variable->GetValue();
    if (const auto* text = data_value.value.get_if<scada::LocalizedText>()) {
      data_value.value = scada::LocalizedText{InLanguage(ToString16(*text))};
    } else if (const auto* texts =
                   data_value.value
                       .get_if<std::vector<scada::LocalizedText>>()) {
      std::vector<scada::LocalizedText> translated;
      for (const scada::LocalizedText& item : *texts)
        translated.emplace_back(InLanguage(ToString16(item)));
      data_value.value = std::move(translated);
    } else {
      continue;
    }
    std::ignore = variable->SetValue(data_value);
  }
}

FixtureTranslation& GetFixtureTranslation() {
  static scada::base::NoDestructor<FixtureTranslation> translation;
  return *translation;
}

std::u16string FixtureText(std::u16string_view text) {
  return GetFixtureTranslation().InLanguage(text);
}

}  // namespace scada::screenshot_generator
