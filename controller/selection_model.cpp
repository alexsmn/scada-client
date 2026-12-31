#include "controller/selection_model.h"

#include "common/formula_util.h"
#include "controller/controller.h"
#include "model/filesystem_node_ids.h"
#include "model/scada_node_ids.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "timed_data/timed_data_property.h"

namespace {

// Whether a selected `node` is a value to show and follow. A file is a Variable
// too, but its value is its whole content, which selecting it must not
// download.
bool HasLiveValue(const NodeRef& node) {
  return node.node_class() == scada::NodeClass::Variable &&
         !IsInstanceOf(node, scada::filesystem::id::FileType);
}

}  // namespace

SelectionModel::SelectionModel(SelectionModelContext&& context)
    : SelectionModelContext{std::move(context)} {
  timed_data_.property_change_handler = [this](const PropertySet& properties) {
    if (properties.is_item_changed())
      Clear();
  };
}

SelectionModel::~SelectionModel() {
  Reset();
}

void SelectionModel::Clear() {
  if (type_ == EMPTY)
    return;
  Reset();
  Changed();
}

void SelectionModel::SelectNode(const NodeRef& node) {
  if (!node) {
    Clear();
    return;
  }

  // Only a repeat of the same SelectNode is a no-op. After SelectEvent the
  // same node is the event's *source* and the selection is still the event;
  // returning early there kept the Inspector on the alarm card when the
  // operator clicked the source in the Explorer.
  if (node_selected_ && node_ == node)
    return;

  Reset();

  type_ = NODE;
  node_ = node;
  node_selected_ = true;
  SubscribeNode();

  if (HasLiveValue(node)) {
    type_ = SPEC;
    timed_data_.Connect(timed_data_service_, node);
  }

  Changed();
}

void SelectionModel::SelectTimedData(const TimedDataSpec& spec) {
  if (type_ == SPEC && timed_data_ == spec)
    return;

  Reset();

  type_ = SPEC;
  timed_data_ = spec;
  timed_data_.SetCurrentOnly();
  node_ = timed_data_.node();
  if (node_)
    SubscribeNode();

  Changed();
}

void SelectionModel::SelectEvent(const scada::Event& event,
                                 const NodeRef& source) {
  Reset();

  type_ = EVENT;
  event_ = event;
  node_ = source;
  if (node_) {
    SubscribeNode();
    // A Variable source also carries its live value, so the value-shaped
    // surfaces (title, current readout) keep working alongside the event.
    if (HasLiveValue(node_))
      timed_data_.Connect(timed_data_service_, node_);
  }

  Changed();
}

void SelectionModel::SelectMultiple() {
  Reset();
  type_ = MULTI;
  Changed();
}

std::u16string SelectionModel::GetTitle() const {
  // A node without a live value, a file or a folder, goes by its own name.
  if (!timed_data_.connected() && node_)
    return node_.display_name().text;
  return timed_data_.GetTitle().text;
}

NodeIdSet SelectionModel::GetMultipleNodeIds() const {
  return multiple_handler ? multiple_handler() : NodeIdSet{};
}

void SelectionModel::Reset() {
  type_ = EMPTY;
  node_selected_ = false;

  if (node_) {
    node_semantic_changed_connection_.disconnect();
    model_changed_connection_.disconnect();
    node_ = nullptr;
  }

  event_.reset();
  timed_data_.Reset();
}

void SelectionModel::SubscribeNode() {
  node_semantic_changed_connection_ = node_.SubscribeNodeSemanticChanged(
      [this](const scada::NodeId& node_id) { OnNodeSemanticChanged(node_id); });
  model_changed_connection_ = node_.SubscribeModelChanged(
      [this](const scada::ModelChangeEvent& event) { OnModelChanged(event); });
}

void SelectionModel::Changed() {
  if (change_handler)
    change_handler();
}

void SelectionModel::OnNodeSemanticChanged(const scada::NodeId& node_id) {
  if (node_.node_id() == node_id)
    Changed();
}

void SelectionModel::OnModelChanged(const scada::ModelChangeEvent& event) {
  if ((event.verb & scada::ModelChangeEvent::NodeDeleted) &&
      (event.node_id == node_.node_id())) {
    Clear();
  }
}
