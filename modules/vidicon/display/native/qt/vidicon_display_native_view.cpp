#include "vidicon/display/native/qt/vidicon_display_native_view.h"

#include "aui/dialog_service.h"
#include "aui/show_message_box.h"
#include "aui/translation.h"
#include "base/blinker.h"
#include "base/u16format.h"
#include "controller/controller_delegate.h"
#include "controller/selection_model.h"
#include "display_frame/qt/display_frame.h"
#include "display_view/display_live_data.h"
#include "display_view/display_runtime.h"
#include "display_view/qt/display_widget.h"
#include "filesystem/file_util.h"
#include "modules/write/write_service.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "services/display_selection_registry.h"
#include "timed_data/timed_data_spec.h"

#include <QGuiApplication>

#include <algorithm>
#include <exception>
#include <optional>

namespace {

// The objects `widget`'s display shows, published as its contents: every
// data source that names a node. A VDS shape's name is its binding, but a
// cosmetic shape is named too, so a name that is not a node id is skipped.
// Nullopt when the runtime names no data source at all -- one from before
// 2026-10-26 answers zero for every VDS document, which says nothing about
// the display; it then publishes no objects, and the Events pane's «События
// этого окна» scope lists nothing for it.
std::optional<std::vector<scada::NodeId>> DisplayObjects(
    const DisplayWidget& widget) {
  const std::vector<std::string> data_sources = widget.DataSources();
  if (data_sources.empty())
    return std::nullopt;
  std::vector<scada::NodeId> objects;
  for (const std::string& data_source : data_sources) {
    try {
      scada::NodeId node_id = scada::NodeId::FromString(data_source);
      if (!node_id.is_null())
        objects.push_back(std::move(node_id));
    } catch (const std::exception&) {
      // Not a node id: a label or a decorative shape.
    }
  }
  return objects;
}

}  // namespace

// VidiconDisplayNativeView

VidiconDisplayNativeView::VidiconDisplayNativeView(
    VidiconDisplayNativeViewContext&& context)
    : VidiconDisplayNativeViewContext{std::move(context)},
      selection_{{timed_data_service_}} {
  selection_.multiple_handler = [this] {
    return NodeIdSet(picked_.begin(), picked_.end());
  };
}

VidiconDisplayNativeView::~VidiconDisplayNativeView() {
  // Only if the strip is still showing OUR selection; another display opened
  // since would own it, and blanking that is the failure the owner check in
  // `DisplaySelectionRegistry` exists to prevent.
  display_selection_registry_.ClearSelection(this);
}

std::unique_ptr<UiView> VidiconDisplayNativeView::Init(
    const WindowDefinition& definition) {
  path_ = definition.path;

  auto widget = std::make_unique<DisplayWidget>();

  auto full_path = GetPublicFilePath(path_);
  widget->Open(full_path, DisplayDocumentKind::kVds);
  // The runtime is loaded by now; say in the status strip if it is too old to
  // mark bad readings (backlog 1006).
  display_selection_registry_.SetRuntimeNotice(
      DisplayRuntimeQualityNotice(DisplayRuntime::Get()));

  const QString title =
      widget->title().isEmpty()
          ? QString::fromStdU16String(full_path.stem().u16string())
          : widget->title();
  controller_delegate_.SetTitle(title.toStdU16String());

  widget->set_selection_callback(
      [this](const std::optional<DisplayShapeHit>& hit) {
        // A click on bare page clears the selection, the picked set and the
        // status strip's readout of it.
        if (!hit) {
          picked_.clear();
          selection_.Clear();
          display_selection_registry_.ClearSelection(this);
          return;
        }

        display_selection_registry_.SetSelection(
            this, DisplayShapeLabel(*hit).toStdU16String());
        SelectDataSource(hit->data_source);
      });

  // Wrap the renderer in the display frame — Live indicator, hotspot
  // breadcrumb, zoom / fit / export, and the bay strips. The frame reparents
  // (owns) the renderer, so the unique_ptr is released once ownership has
  // moved into it.
  //
  // This used to be conditional: WrapDisplayInFrame returned the bare widget
  // under the legacy theme, and the caller had to detect that by identity.
  // `15bd4e48b` removed the legacy theme, so the frame is now unconditional
  // and there is no bare-widget route left to detect.
  QWidget* framed = WrapDisplayInFrame(
      widget.get(), title,
      DisplayFrameContext{.session_service = &session_service_});
  if (std::optional<std::vector<scada::NodeId>> objects =
          DisplayObjects(*widget)) {
    objects_ = NodeIdSet(objects->begin(), objects->end());
  }

  frame_ = static_cast<DisplayFrame*>(framed);
  widget_ = widget.release();

  // What puts live values on the schematic itself: each address the shapes'
  // tags name is subscribed like a table cell's formula, and its reading
  // drives the shapes' own formulas in the renderer. Until this, a Vidicon
  // display showed values only in the frame's Measurements strip.
  live_data_ = std::make_unique<DisplayLiveData>(
      timed_data_service_, widget_->DataSources(),
      [this](const DisplayDataSourceReading& reading) {
        if (!widget_)
          return;
        widget_->ShowReading(reading);
        widget_->SetAlarmMarked(
            reading.data_source,
            reading.alerting && blinker_manager_.GetState());
      });
  blink_connection_ =
      blinker_manager_.Subscribe([this](bool state) { OnBlink(state); });

  return std::unique_ptr<UiView>{framed};
}

void VidiconDisplayNativeView::SelectDataSource(std::string_view data_source) {
  // An unbound shape is highlighted like any other, so the previous object
  // must not stay selected behind it (backlog 907).
  if (data_source.empty()) {
    picked_.clear();
    selection_.Clear();
    return;
  }
  // Through the formula service, as the schematic subscribes: a tag's
  // `{VIDICON.Share.1\…}` address is a channel path, not a node id.
  try {
    TimedDataSpec spec{timed_data_service_, data_source};
    const scada::NodeId node_id = spec.node_id();
    // Cmd/Ctrl-click adds the element to the picked set; a plain click starts
    // a new one. Two or more read as a multiple selection in the Inspector.
    const bool extend =
        QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier) &&
        !node_id.is_null() && !picked_.empty();
    if (extend) {
      if (std::ranges::find(picked_, node_id) == picked_.end())
        picked_.push_back(node_id);
    } else {
      picked_.clear();
      if (!node_id.is_null())
        picked_.push_back(node_id);
    }
    if (picked_.size() >= 2) {
      selection_.SelectMultiple();
    } else {
      selection_.SelectTimedData(std::move(spec));
    }
  } catch (const std::exception&) {
    picked_.clear();
    selection_.Clear();
  }
}

void VidiconDisplayNativeView::OnBlink(bool state) {
  if (!live_data_ || !widget_)
    return;
  for (const std::string& data_source : live_data_->AlertingDataSources())
    widget_->SetAlarmMarked(data_source, state);
}

void VidiconDisplayNativeView::Save(WindowDefinition& definition) {
  definition.path = path_;
}

void VidiconDisplayNativeView::ExecCommand(const QString& command_name,
                                           const QVariantList& arguments) {
  // TODO: Introduce constants.
  if (command_name == "OpenWriteWin") {
    if (arguments.size() != 1) {
      // Display command arguments are external data. TODO: Log error.
      return;
    }

    OpenWriteWin(arguments[0].toString(), /*manual*/ false);

  } else if (command_name == "OpenWriteManWin") {
    if (arguments.size() != 1) {
      // Display command arguments are external data. TODO: Log error.
      return;
    }

    OpenWriteWin(arguments[0].toString(), /*manual*/ true);
  }
}

void VidiconDisplayNativeView::OpenWriteWin(const QString& data_source,
                                            bool manual) {
  scada::NodeId node_id;
  try {
    node_id = scada::NodeId::FromString(data_source.toStdString());
  } catch (const std::exception&) {
  }

  if (node_id.is_null()) {
    // A translated format, so Translate() wraps the format string and
    // u16format substitutes into the result — not the other way round.
    ShowMessageBox(executor_, dialog_service_,
                   u16format(Translate("Invalid Vidicon object address: {}."),
                             data_source.toStdU16String()),
                   /*title=*/{}, MessageBoxMode::Error);
    return;
  }

  write_service_.ExecuteWriteDialog(dialog_service_, node_id, manual);
}
