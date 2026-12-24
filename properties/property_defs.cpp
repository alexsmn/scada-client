#include "properties/property_defs.h"

#include "aui/color.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/format_time.h"
#include "base/utf_convert.h"
#include "common/report_table.h"
#include "model/data_items_node_ids.h"
#include "node_service/node_service.h"
#include "properties/property_context.h"
#include "properties/property_util.h"
#include "properties/transport/transport_dialog.h"
#include "scada/node_management_service.h"
#include "services/task_manager.h"

#include <transport/transport_string.h>
#include <tuple>

namespace {

// The "use the palette default" choice, and the label `GetText` returns for
// an out-of-range colour index. A function, not a namespace-scope constant:
// the text is translated, and there is no QApplication at static-init time.
std::u16string DefaultColorString() {
  return Translate("<Default>");
}

NodeRef GetTargetTypeDefinition(const NodeRef& type_definition,
                                const scada::NodeId& reference_type_id) {
  for (auto t = type_definition; t; t = t.supertype()) {
    if (auto target_type_definition = t.target(reference_type_id))
      return target_type_definition;
  }
  return nullptr;
}

// By this computer's clock; empty for the null time.
std::u16string FormatDateTime(scada::Time time) {
  if (scada::IsNull(time))
    return {};
  return UtfConvert<char16_t>(
      FormatTime(time, TIME_FORMAT_DATE | TIME_FORMAT_TIME));
}

}  // namespace

// ReferencePropertyDefinition

std::u16string ReferencePropertyDefinition::GetText(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  auto target_type_definition =
      GetTargetTypeDefinition(node.type_definition(), prop_decl_id);
  if (!target_type_definition) {
    return std::u16string();
  }

  if (auto target = node.target(prop_decl_id))
    return ToString16(target.display_name());
  else
    return ChoiceNone();
}

void ReferencePropertyDefinition::SetText(const PropertyContext& context,
                                          const NodeRef& node,
                                          const scada::NodeId& prop_decl_id,
                                          const std::u16string& text) const {
  auto target_type_definition =
      GetTargetTypeDefinition(node.type_definition(), prop_decl_id);
  if (!target_type_definition)
    return;

  NodeRef target;
  if (text != ChoiceNone()) {
    target = FindNodeByNameAndType(
        context.node_service_.GetNode(scada::id::ObjectsFolder), text,
        target_type_definition.node_id());
  }

  auto old_ref_node = node.target(prop_decl_id);
  if (old_ref_node == target)
    return;

  if (old_ref_node) {
    std::ignore = context.task_manager_.PostDeleteReference(
        prop_decl_id, node.node_id(), old_ref_node.node_id());
  }
  if (target) {
    std::ignore = context.task_manager_.PostAddReference(
        prop_decl_id, node.node_id(), target.node_id());
  }
}

scada::aui::EditData ReferencePropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  scada::aui::EditData result{scada::aui::EditData::EditorType::DROPDOWN};

  auto objects = context.node_service_.GetNode(scada::id::ObjectsFolder);
  auto target_type_definition =
      GetTargetTypeDefinition(node.type_definition(), prop_decl_id);

  result.async_choice_handler = MakeAsyncChoiceHandler(
      context.executor_,
      context.node_service_.GetNode(scada::id::ObjectsFolder),
      target_type_definition.node_id());

  return result;
}

bool ReferencePropertyDefinition::IsReadOnly(
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  return !GetTargetTypeDefinition(node.type_definition(), prop_decl_id);
}

std::u16string BoolPropertyDefinition::GetText(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  auto prop = node[prop_decl_id];
  if (!prop)
    return std::u16string();

  auto bool_value = prop.value().get_or(false);
  return bool_value ? scada::Variant::TrueLabel()
                    : scada::Variant::FalseLabel();
}

scada::aui::EditData BoolPropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  scada::aui::EditData result{scada::aui::EditData::EditorType::DROPDOWN};
  result.choices = {scada::Variant::FalseLabel(), scada::Variant::TrueLabel()};
  return result;
}

// DateTimePropertyDefinition

std::u16string DateTimePropertyDefinition::GetText(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  return FormatDateTime(
      node[prop_decl_id].value().get_or(scada::Time{scada::kNullTime}));
}

void DateTimePropertyDefinition::SetText(const PropertyContext& context,
                                         const NodeRef& node,
                                         const scada::NodeId& prop_decl_id,
                                         const std::u16string& text) const {}

scada::aui::EditData DateTimePropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  return {.editor_type = scada::aui::EditData::EditorType::NONE};
}

// LiveValuePropertyDefinition

// static
std::u16string LiveValuePropertyDefinition::FormatValue(
    const scada::Variant& value) {
  if (value.is_null())
    return {};
  if (const scada::Time* time = value.get_if<scada::Time>())
    return FormatDateTime(*time);
  if (const scada::String* text = value.get_if<scada::String>();
      text && *text == scada::kReportRunning) {
    return Translate("Being built");
  }
  return ToString16(value);
}

void LiveValuePropertyDefinition::SetText(const PropertyContext& context,
                                          const NodeRef& node,
                                          const scada::NodeId& prop_decl_id,
                                          const std::u16string& text) const {}

scada::aui::EditData LiveValuePropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  return {.editor_type = scada::aui::EditData::EditorType::NONE};
}

std::u16string EnumPropertyDefinition::GetText(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  const auto& property = node[prop_decl_id];
  if (!property)
    return std::u16string();

  int int_value;
  if (!property.value().get(int_value))
    return std::u16string();

  auto enum_strings_value = property.data_type()["EnumStrings"].value();
  auto* enum_strings =
      enum_strings_value.get_if<std::vector<scada::LocalizedText>>();
  if (!enum_strings || int_value < 0 ||
      int_value >= static_cast<int>(enum_strings->size()))
    return std::u16string();

  return (*enum_strings)[int_value].text;
}

void EnumPropertyDefinition::SetText(const PropertyContext& context,
                                     const NodeRef& node,
                                     const scada::NodeId& prop_decl_id,
                                     const std::u16string& text) const {
  const auto& property = node[prop_decl_id];
  if (!property)
    return;

  auto enum_strings_value = property.data_type()["EnumStrings"].value();
  auto* enum_strings =
      enum_strings_value.get_if<std::vector<scada::LocalizedText>>();
  if (!enum_strings)
    return;

  auto i = std::find(enum_strings->begin(), enum_strings->end(), text);
  if (i == enum_strings->end())
    return;

  int int_value = static_cast<int>(i - enum_strings->begin());
  std::ignore = context.task_manager_.PostUpdateTask(
      node.node_id(), {}, {{prop_decl_id, int_value}});
}

scada::aui::EditData EnumPropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  const auto& type_definition = node.type_definition();
  const auto& property_declaration = type_definition[prop_decl_id];
  if (!property_declaration)
    return scada::aui::EditData{scada::aui::EditData::EditorType::NONE};

  scada::aui::EditData result{scada::aui::EditData::EditorType::DROPDOWN};

  auto enum_strings_value =
      property_declaration.data_type()["EnumStrings"].value();
  if (const auto* enum_strings =
          enum_strings_value.get_if<std::vector<scada::LocalizedText>>()) {
    result.choices.reserve(enum_strings->size());
    for (const auto& choice : *enum_strings)
      result.choices.push_back(choice.text);
  }

  return result;
}

// TransportPropertyDefinition

scada::aui::EditData TransportPropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  return {.editor_type = scada::aui::EditData::EditorType::BUTTON};
}

void TransportPropertyDefinition::HandleEditButton(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  auto text = GetText(context, node, prop_decl_id);

  transport::TransportString transport_string{UtfConvert<char>(text)};
  CoSpawn(
      context.executor_,
      [context, node, prop_decl_id,
       transport_string = std::move(transport_string)]() -> Awaitable<void> {
        auto updated_transport_string = co_await ShowTransportDialog(
            context.dialog_service_, transport_string);
        auto text = UtfConvert<char16_t>(updated_transport_string.ToString());
        SetTextHelper(context, node, prop_decl_id, text);
      });
}

// ColorPropertyDefinition

std::u16string ColorPropertyDefinition::GetText(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  auto value = node[prop_decl_id].value();
  auto color_index = value.get_or(-1);
  if (color_index >= 0 &&
      color_index < static_cast<int>(scada::aui::GetColorCount()))
    return std::u16string{scada::aui::GetColorName(color_index)};
  else
    return DefaultColorString();
}

void ColorPropertyDefinition::SetText(const PropertyContext& context,
                                      const NodeRef& node,
                                      const scada::NodeId& prop_decl_id,
                                      const std::u16string& text) const {
  if (text.empty())
    return;

  int color = scada::aui::FindColorName(text.c_str());
  std::ignore = context.task_manager_.PostUpdateTask(node.node_id(), {},
                                                     {{prop_decl_id, color}});
}

scada::aui::EditData ColorPropertyDefinition::GetPropertyEditor(
    const PropertyContext& context,
    const NodeRef& node,
    const scada::NodeId& prop_decl_id) const {
  scada::aui::EditData result{scada::aui::EditData::EditorType::DROPDOWN};
  result.choices.reserve(1 + scada::aui::GetColorCount());
  result.choices.emplace_back(DefaultColorString());
  for (size_t i = 0; i < scada::aui::GetColorCount(); i++)
    result.choices.emplace_back(scada::aui::GetColorName(i));
  return result;
}
