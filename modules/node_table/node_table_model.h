#pragma once

#include "base/any_executor.h"
#include "base/lifetime.h"

#include "aui/models/fixed_row_model.h"
#include "aui/models/grid_model.h"
#include "base/awaitable.h"
#include "base/cancelation.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_ref.h"
#include "properties/property_context.h"

#include <boost/signals2/connection.hpp>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>

namespace scada {
class AttributeService;
}

class NodeService;
class PropertyDefinition;
class PropertyService;

class NodeTableModel : private PropertyContext,
                       public scada::aui::GridModel,
                       private scada::aui::FixedRowModel::Delegate,
                       public std::enable_shared_from_this<NodeTableModel> {
 public:
  NodeTableModel(AnyExecutor executor,
                 PropertyService& property_service,
                 scada::AttributeService& attribute_service,
                 PropertyContext&& context);
  virtual ~NodeTableModel() override;

  const NodeRef& parent_node() const SCADA_LIFETIME_BOUND {
    return parent_node_;
  }
  void SetParentNode(const NodeRef& parent_node);

  scada::aui::FixedRowModel& row_model() SCADA_LIFETIME_BOUND {
    return row_model_;
  }
  scada::aui::ColumnHeaderModel& column_model() SCADA_LIFETIME_BOUND {
    return column_model_;
  }

  NodeRef node(int index) const {
    return index < static_cast<int>(rows_.size()) ? rows_[index].node
                                                  : NodeRef();
  }

  const scada::NodeId& sort_property_id() const SCADA_LIFETIME_BOUND {
    return sort_property_id_;
  }
  void SetSorting(const scada::NodeId& property_id);

  // A read-only table offers no editor and refuses new cell text.
  void set_read_only(bool read_only) { read_only_ = read_only; }

  // GridModel
  virtual void GetCell(scada::aui::GridCell& cell) override;
  virtual bool SetCellText(int row,
                           int column,
                           const std::u16string& text) override;
  virtual scada::aui::EditData GetEditData(int row, int column) override;

  // True until the columns and the first set of rows have been read, or the
  // read failed. It goes false once and never returns to true.
  bool loading() const { return loading_; }

  // Invoked once, when loading() turns false.
  std::function<void()> loaded_handler;

  // How long after a failed read the table is loaded again.
  std::chrono::milliseconds reload_pause = kNodeRereadPause;

 private:
  using PropertyDefs =
      std::vector<std::pair<NodeRef /*prop_decl*/, const PropertyDefinition*>>;

  struct Row {
    NodeRef node;
    std::vector<scada::NodeId> additional_targets;
    // What the server last answered for the live columns, by declaration.
    std::map<scada::NodeId, scada::Variant> live_values;
  };

  void FetchRow(Row& row) const;
  void FinishLoading();

  void UpdateColumns(const PropertyDefs& property_defs);
  void UpdateRows();
  // Loads the table again a little later. Nobody else would: it has no rows and
  // follows no changes until it is loaded.
  void ScheduleReload(const scada::Status& status);
  void UpdatedReferencingNodes(const scada::NodeId& node_id);

  bool IsMatchingNode(const NodeRef& node) const;
  void Update(const NodeRef& node);
  void Delete(const scada::NodeId& node_id);
  int FindRowIndex(const scada::NodeId& node_id) const;
  std::vector<std::pair<int, int>> FindUpdatedRanges(
      const scada::NodeId& node_id) const;

  // Reads the live columns of every row now, and again every few seconds.
  void StartLiveRefresh();
  void ScheduleLiveRefresh();
  Awaitable<void> ReadLiveValues();

  void ScheduleSort();
  void ScheduleSortHelper();
  void Sort();

  // views::FixedRowModel::Delegate
  virtual int GetRowCount() override;
  virtual std::u16string GetRowTitle(int row) override;

  void OnModelChanged(const scada::ModelChangeEvent& event);
  void OnNodeSemanticChanged(const scada::NodeId& node_id);

  bool read_only_ = false;

  const AnyExecutor executor_;
  PropertyService& property_service_;
  scada::AttributeService& attribute_service_;

  scada::aui::FixedRowModel row_model_{*this};
  scada::aui::ColumnHeaderModel column_model_;

  NodeRef parent_node_;

  struct Column {
    scada::AttributeId attr_id;
    NodeRef property_declaration;
    const PropertyDefinition* prop_def;
    // The declaration's name, copied while it is loaded: the declaration may be
    // unloaded later, and its live values are read by name all along.
    std::string browse_name;
  };

  std::vector<Column> columns_;

  std::vector<Row> rows_;

  bool loading_ = true;

  bool live_refresh_running_ = false;
  bool live_refresh_scheduled_ = false;

  bool sort_scheduled_ = false;
  bool sort_needed_ = false;
  scada::NodeId sort_property_id_;

  Cancelation cancelation_;

  boost::signals2::scoped_connection model_changed_connection_;
  boost::signals2::scoped_connection node_semantic_changed_connection_;
};
