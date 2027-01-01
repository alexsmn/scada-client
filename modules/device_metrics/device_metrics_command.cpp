#include "modules/device_metrics/device_metrics_command.h"

#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/boost_log.h"
#include "common/formula_util.h"
#include "controller/action.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/selection_model.h"
#include "controller/window_info.h"
#include "core/selection_command_context.h"
#include "main_window/main_window_interface.h"
#include "model/devices_node_ids.h"
#include "modules/device_metrics/node_collector.h"
#include "modules/sheet/sheet_component.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "resources/common_resources.h"
#include "ui/common/client_utils.h"

#include <utility>

DeviceMetricsModule::DeviceMetricsModule(DeviceMetricsModuleContext&& context)
    : DeviceMetricsModuleContext{std::move(context)} {
  ui_command_registry_.AddAction(Action{.command_id_ = ID_OPEN_DEVICE_METRICS,
                                        .category_ = CATEGORY_SPECIFIC,
                                        .title_ = Translate("Metrics")});
  selection_commands_.AddCommand(BasicCommand<SelectionCommandContext>{
      .command_id = ID_OPEN_DEVICE_METRICS,
      .execute_handler =
          [executor = executor_](const SelectionCommandContext& context) {
            CoSpawn(
                executor,
                [executor, main_window = context.main_window.GetRef(),
                 node = context.selection.node()]() mutable -> Awaitable<void> {
                  const scada::StatusOr<WindowDefinition> window_definition =
                      co_await MakeDeviceMetricsWindowDefinitionAsync(executor,
                                                                      node);
                  if (!window_definition.ok()) {
                    BoostLogger logger{LOG_NAME("DeviceMetrics")};
                    LOG_WARNING(logger)
                        << "The metrics of the device cannot be shown"
                        << LOG_TAG("Status",
                                   ToString(window_definition.status()));
                    co_return;
                  }
                  if (MainWindowInterface* window = main_window.get())
                    co_await window->OpenView(*window_definition);
                  co_return;
                });
          },
      .available_handler =
          [](const SelectionCommandContext& context) {
            return IsInstanceOf(context.selection.node(),
                                scada::devices::id::DeviceType);
          }});
}

WindowDefinition MakeDeviceMetricsWindowDefinitionSync(
    std::u16string title,
    std::span<const NodeRef> devices) {
  WindowDefinition win(kSheetWindowInfo);
  win.title = std::move(title);

  // No width is given: the sheet fits a column to what is in it, and takes a
  // width written here for one that was set by hand.

  // Header cells are marked `header` rather than given a fill. They used to be
  // painted Rgba{227, 227, 227}, and a colour set here is *window definition*
  // data — it is serialised into the page and read back whatever appearance
  // the client is running, so the band survived into the dark and
  // high-contrast themes as a light stripe. The flag is resolved against the
  // palette when the cell is drawn, so the band follows the theme (task 696).

  // Header.
  auto data_variable_decls = CollectVariables(devices) | to_vector;
  for (size_t i = 0; i < data_variable_decls.size(); ++i) {
    WindowItem& cell = win.AddItem("SheetCell");
    cell.SetInt("row", i + 2);
    cell.SetInt("col", 1);
    cell.SetString("text", ToString16(data_variable_decls[i].display_name()));
    cell.SetString("align", "right");
    cell.SetBool("header", true);
  }

  // Items.
  for (size_t i = 0; i < devices.size(); ++i) {
    const auto& device = devices[i];

    // Item header.
    {
      WindowItem& cell = win.AddItem("SheetCell");
      cell.SetInt("row", 1);
      cell.SetInt("col", i + 2);
      cell.SetString("text", ToString16(device.display_name()));
      cell.SetBool("header", true);
    }

    // Metric cells.
    for (size_t j = 0; j < data_variable_decls.size(); ++j) {
      if (auto data_variable = device[data_variable_decls[j].browse_name()]) {
        auto& cell = win.AddItem("SheetCell");
        cell.SetInt("row", j + 2);
        cell.SetInt("col", i + 2);
        auto formula = MakeNodeIdFormula(data_variable.node_id());
        cell.SetString("text", '=' + formula);
      }
    }
  }

  return win;
}

Awaitable<scada::StatusOr<WindowDefinition>>
MakeDeviceMetricsWindowDefinitionAsync(AnyExecutor executor,
                                       const NodeRef& device) {
  if (!device.type_definition()) {
    co_return scada::StatusCode::Bad_WrongTypeId;
  }

  auto devices = co_await CollectNodesRecursiveAsync(
      std::move(executor), device, scada::devices::id::DeviceType);
  auto title = ToString16(device.display_name());
  co_return MakeDeviceMetricsWindowDefinitionSync(std::move(title), devices);
}
