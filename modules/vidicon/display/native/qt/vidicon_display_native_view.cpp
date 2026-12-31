#include "vidicon/display/native/qt/vidicon_display_native_view.h"

#include "aui/dialog_service.h"
#include "aui/show_message_box.h"
#include "aui/translation.h"
#include "base/blinker.h"
#include "base/u16format.h"
#include "controller/command_handler.h"
#include "controller/controller_delegate.h"
#include "controller/selection_model.h"
#include "display_frame/qt/display_frame.h"
#include "display_view/display_live_data.h"
#include "display_view/display_runtime.h"
#include "display_view/qt/display_widget.h"
#include "events/acknowledge_permission.h"
#include "filesystem/file_util.h"
#include "modules/write/write_availability.h"
#include "node_service/node_util.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "scada/authorization.h"
#include "scada/session_service.h"
#include "services/display_selection_registry.h"
#include "timed_data/timed_data.h"
#include "timed_data/timed_data_service.h"
#include "timed_data/timed_data_spec.h"
#include "vidicon/display/native/vidicon_display_component.h"
#include "vidicon/display/native/vidicon_display_menu_model.h"

#include <QGuiApplication>
#include <QLatin1StringView>
#include <QString>

#include <algorithm>
#include <exception>
#include <optional>
#include <utility>

namespace {

constexpr QLatin1StringView kVidiconDisplayExtension{".vds"};

// Says that the window `command_id` opens is not to be had for an object.
std::u16string UnavailableText(unsigned command_id) {
  return command_id == ID_WRITE
             ? Translate("Control is not available for this object.")
             : Translate("Manual input is not available for this object.");
}

// As long as an operator can be expected to still wait for a window.
constexpr std::chrono::seconds kWindowTimeout{10};

// The object whose alarms `data_source` stands for: an alarm tag is asked for
// the object it watches, as DisplayLiveData asks.
std::shared_ptr<TimedData> AlarmData(TimedDataService& timed_data_service,
                                     const std::string& data_source) {
  return timed_data_service.GetFormulaTimedData(
      DisplayAlarmTagObject(data_source).value_or(data_source), {});
}

// Whether `data`, or an operand of its formula, has an unacknowledged alarm.
// A formula has none of its own, and acknowledging it acknowledges its
// operands.
bool HasAlarm(const TimedData& data) {
  return data.IsAlerting() ||
         std::ranges::any_of(data.GetOperands(), [](const auto& operand) {
           return operand && HasAlarm(*operand);
         });
}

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
  window_timer_.setSingleShot(true);
  window_timer_.setInterval(kWindowTimeout);
  QObject::connect(&window_timer_, &QTimer::timeout, [this] {
    ++window_request_;
    // Said to who still waits: not over another object or another view.
    if (picked_ == window_picked_ && controller_delegate_.IsActiveView())
      ShowError(Translate("The object is still loading. Try again."));
  });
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

  widget->set_menu_callback(
      [this](const QPoint& point, const std::vector<DisplayAction>& actions) {
        // Bare page has neither items of its own nor an object.
        if (widget_ && (widget_->selection() || !actions.empty()))
          ShowMenu(point, actions);
      });
  widget->set_action_callback(
      [this](const std::vector<DisplayAction>& actions) {
        RunFirstAction(actions);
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

void VidiconDisplayNativeView::ShowMenu(
    const scada::aui::Point& point,
    const std::vector<DisplayAction>& actions) {
  // The menu runs until it closes, and an item of it, or work done meanwhile,
  // may close this view.
  std::vector<DisplayAction> items = actions;
  for (DisplayAction& item : items) {
    if (!IsActionAvailable(item))
      item.disabled = true;
  }
  VidiconDisplayMenuModel menu{
      std::move(items),
      [this, alive = cancelation_.ref()](const DisplayAction& action) {
        if (!alive.canceled())
          RunAction(action);
      }};
  controller_delegate_.ShowPopupMenu(&menu.model(), point,
                                     /*right_click=*/true);
}

void VidiconDisplayNativeView::RunFirstAction(
    const std::vector<DisplayAction>& actions) {
  if (actions.empty())
    return;
  const auto available =
      std::ranges::find_if(actions, [this](const DisplayAction& action) {
        return !action.disabled && IsActionAvailable(action);
      });
  if (available != actions.end()) {
    RunAction(*available);
    return;
  }
  // With none available, the first with a reason says it. An acknowledgement
  // has none while nothing is waiting.
  const auto refused =
      std::ranges::find_if(actions, [this](const DisplayAction& action) {
        if (action.kind != DisplayActionKind::kAcknowledge)
          return true;
        const std::shared_ptr<TimedData> data =
            AlarmData(timed_data_service_, action.target);
        return data && HasAlarm(*data);
      });
  if (refused != actions.end())
    RunAction(*refused);
}

void VidiconDisplayNativeView::RunAction(const DisplayAction& action) {
  if (action.disabled)
    return;
  switch (action.kind) {
    case DisplayActionKind::kManualInput:
      OpenObjectWindow(action.target, ID_WRITE_MANUAL);
      return;
    case DisplayActionKind::kControl:
      OpenObjectWindow(action.target, ID_WRITE);
      return;
    case DisplayActionKind::kAcknowledge:
      Acknowledge(action.target);
      return;
    case DisplayActionKind::kOpenDisplay:
      OpenLinkedDisplay(action.target);
      return;
  }
}

bool VidiconDisplayNativeView::IsActionAvailable(
    const DisplayAction& action) const {
  switch (action.kind) {
    case DisplayActionKind::kManualInput:
    case DisplayActionKind::kControl: {
      const std::shared_ptr<TimedData> data =
          timed_data_service_.GetFormulaTimedData(action.target, {});
      // A formula over several objects has no window, and an account that may
      // only watch gets none (WriteModule).
      return data && !data->IsError() && data->GetOperands().empty() &&
             session_service_.HasProcessPermission(
                 scada::RequiredPermissions(scada::Capability::kControl));
    }
    case DisplayActionKind::kAcknowledge: {
      const std::shared_ptr<TimedData> data =
          AlarmData(timed_data_service_, action.target);
      return data && HasAlarm(*data) && CanAcknowledgeEvents(session_service_);
    }
    case DisplayActionKind::kOpenDisplay:
      return true;
  }
  return false;
}

void VidiconDisplayNativeView::Acknowledge(const std::string& data_source) {
  const std::shared_ptr<TimedData> data =
      AlarmData(timed_data_service_, data_source);
  if (!data || !HasAlarm(*data))
    return;
  // Not sent for the server to refuse (backlog 1070).
  if (!CanAcknowledgeEvents(session_service_)) {
    ShowError(AcknowledgeNotPermittedReason());
    return;
  }
  data->Acknowledge();
}

void VidiconDisplayNativeView::OpenObjectWindow(const std::string& data_source,
                                                unsigned command_id) {
  // Only the last window asked for is waited for, whatever becomes of this one.
  ++window_request_;
  window_timer_.stop();
  // The shell acts on the active view. A press moves the keyboard focus here,
  // which activates the view, but not when the focus was here already.
  controller_delegate_.Focus();
  // The shape stays the selected one, now for the object the shell acts on.
  if (widget_)
    widget_->SelectObjectOfShape(data_source);
  picked_.clear();
  SelectDataSource(data_source);
  if (picked_.empty()) {
    // An address the server has not answered for yet is no wrong one.
    const std::shared_ptr<TimedData> data =
        timed_data_service_.GetFormulaTimedData(data_source, {});
    if (data && !data->IsError()) {
      // A formula over several objects never becomes one.
      ShowError(data->GetOperands().empty()
                    ? Translate("The object is still loading. Try again.")
                    : UnavailableText(command_id));
      return;
    }
    // A translated format, so Translate() wraps the format string and
    // u16format substitutes into the result — not the other way round.
    ShowError(u16format(Translate("Invalid Vidicon object address: {}."),
                        QString::fromStdString(data_source).toStdU16String()));
    return;
  }
  window_picked_ = picked_;
  window_timer_.start();
  CoSpawn(executor_, cancelation_,
          [this, node = selection_.node(), picked = picked_, command_id,
           request = window_request_] {
            return OpenWindowOf(node, picked, command_id, request);
          });
}

Awaitable<void> VidiconDisplayNativeView::OpenWindowOf(
    NodeRef node,
    std::vector<scada::NodeId> picked,
    unsigned command_id,
    int request) {
  const CancelationRef alive = cancelation_.ref();
  // Whether an object has an output to command is one of its properties.
  scada::Status status{scada::StatusCode::Good};
  if (command_id == ID_WRITE)
    status = co_await FetchWriteBlock(node);
  else if (node && !node.fetched())
    node = co_await node.Fetch(NodeFetchStatus::NodeOnly);
  if (node)
    (void)co_await FetchTypeHierarchy(node);
  // By now the window may be closed or left, another object picked in it, or
  // the same asked for again. The command acts on the active view's selection,
  // which must be the object asked for.
  if (alive.canceled() || request != window_request_)
    co_return;
  window_timer_.stop();
  if (picked_ != picked || !controller_delegate_.IsActiveView())
    co_return;
  // Not read is no reason to say that it has no output.
  if (!status) {
    ShowError(ToString16(status) + u'.');
    co_return;
  }
  // The shell's own command, with the rights and the object type it asks for.
  CommandHandler* handler = controller_delegate_.ResolveViewCommand(command_id);
  if (!handler || !handler->IsCommandEnabled(command_id)) {
    std::u16string reason = handler
                                ? handler->GetCommandDisabledReason(command_id)
                                : std::u16string{};
    ShowError(reason.empty() ? UnavailableText(command_id) : std::move(reason));
    co_return;
  }
  handler->ExecuteCommand(command_id);
}

void VidiconDisplayNativeView::OpenLinkedDisplay(const std::string& file) {
  // Vidicon ran on Windows alone, so its paths have backslashes.
  std::string path = file;
  std::ranges::replace(path, '\\', '/');
  const std::optional<std::filesystem::path> target = ResolveDisplayHyperlink(
      std::filesystem::path{std::u8string{path.begin(), path.end()}}, path_);
  if (!target ||
      // Not string(), which throws on Windows for a name of another code page.
      QString::fromStdU16String(target->extension().u16string())
              .compare(kVidiconDisplayExtension, Qt::CaseInsensitive) != 0) {
    ShowError(u16format(Translate("This display cannot be opened: {}."),
                        QString::fromStdString(file).toStdU16String()));
    return;
  }
  WindowDefinition definition{kVidiconDisplayWindowInfo};
  definition.path = *target;
  controller_delegate_.OpenView(definition);
}

void VidiconDisplayNativeView::ShowError(std::u16string message) {
  ShowMessageBox(executor_, dialog_service_, std::move(message),
                 /*title=*/{}, MessageBoxMode::Error);
}
