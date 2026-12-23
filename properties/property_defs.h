#pragma once

#include "properties/property_definition.h"
#include "scada/variant.h"

using PropertyValue = std::pair<std::u16string, bool /*read_only*/>;

class ReferencePropertyDefinition : public PropertyDefinition {
 public:
  ReferencePropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::LEFT) {}

  // PropertyDefinition
  virtual std::u16string GetText(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual void SetText(const PropertyContext& context,
                       const NodeRef& node,
                       const scada::NodeId& prop_decl_id,
                       const std::u16string& text) const override;
  virtual scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual bool IsReadOnly(const NodeRef& node,
                          const scada::NodeId& prop_decl_id) const override;
};

class BoolPropertyDefinition : public PropertyDefinition {
 public:
  BoolPropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::CENTER) {}

  // PropertyDefinition
  virtual std::u16string GetText(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};

// A time the server maintains, such as a report's last run: shown by this
// computer's clock, never edited. Empty while the server has none.
class DateTimePropertyDefinition : public PropertyDefinition {
 public:
  DateTimePropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::LEFT, 130) {}

  // PropertyDefinition
  std::u16string GetText(const PropertyContext& context,
                         const NodeRef& node,
                         const scada::NodeId& prop_decl_id) const override;
  void SetText(const PropertyContext& context,
               const NodeRef& node,
               const scada::NodeId& prop_decl_id,
               const std::u16string& text) const override;
  scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};

// A value the server maintains and does not announce, such as how a report's
// last run went: read by the table that shows it (see `IsLive`), never edited.
class LiveValuePropertyDefinition : public PropertyDefinition {
 public:
  using PropertyDefinition::PropertyDefinition;

  // The text of a value read from the server; empty for none.
  static std::u16string FormatValue(const scada::Variant& value);

  // PropertyDefinition
  bool IsLive() const override { return true; }
  void SetText(const PropertyContext& context,
               const NodeRef& node,
               const scada::NodeId& prop_decl_id,
               const std::u16string& text) const override;
  scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};

class EnumPropertyDefinition : public PropertyDefinition {
 public:
  EnumPropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::LEFT) {}

  // PropertyDefinition
  virtual std::u16string GetText(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual void SetText(const PropertyContext& context,
                       const NodeRef& node,
                       const scada::NodeId& prop_decl_id,
                       const std::u16string& text) const override;
  virtual scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};

class TransportPropertyDefinition : public PropertyDefinition {
 public:
  TransportPropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::LEFT) {}

  // PropertyDefinition
  virtual scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual void HandleEditButton(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};

class ColorPropertyDefinition : public PropertyDefinition {
 public:
  ColorPropertyDefinition()
      : PropertyDefinition(scada::aui::TableColumn::LEFT) {}

  // PropertyDefinition
  virtual std::u16string GetText(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
  virtual void SetText(const PropertyContext& context,
                       const NodeRef& node,
                       const scada::NodeId& prop_decl_id,
                       const std::u16string& text) const override;
  virtual scada::aui::EditData GetPropertyEditor(
      const PropertyContext& context,
      const NodeRef& node,
      const scada::NodeId& prop_decl_id) const override;
};
