#pragma once

#include "aui/point.h"
#include "base/awaitable.h"
#include "base/cancelation.h"
#include "controller/contents_model.h"
#include "controller/controller.h"
#include "controller/selection_model.h"
#include "display_view/display_runtime.h"
#include "node_service/node_ref.h"

#include <QPointer>
#include <QTimer>
#include <boost/signals2/connection.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class BlinkerManager;
class ControllerDelegate;
class DisplayLiveData;
class DisplayWidget;
class DialogService;
class DisplayFrame;
class DisplaySelectionRegistry;
class NodeEventProvider;
class NodeService;
class QWidget;
class TimedDataService;

namespace scada {
class SessionService;
}

namespace scada::vidicon {
class VidiconClient;
}

struct VidiconDisplayNativeViewContext {
  // An unparseable object address is reported through a message box, which is
  // a lazy awaitable and needs an executor to be spawned on. See
  // `aui/show_message_box.h`.
  const AnyExecutor executor_;
  TimedDataService& timed_data_service_;
  ControllerDelegate& controller_delegate_;
  DialogService& dialog_service_;
  // For the reshelled display frame's bay strips.
  NodeEventProvider& node_event_provider_;
  NodeService& node_service_;
  // Drives the display frame's Live pill (backlog 911).
  scada::SessionService& session_service_;
  // Where the selected element is published for the status strip's `Selected`
  // cell. The view cannot reach the status bar itself -- it is built once for
  // the window -- so the registry is the seam. ADR 0012 phase 5.
  DisplaySelectionRegistry& display_selection_registry_;
  // Blinks the elements whose objects have an unacknowledged alarm.
  BlinkerManager& blinker_manager_;
};

// A Vidicon display in a workspace tab. Besides the drawing it publishes, as a
// read-only ContentsModel, the objects the drawing shows: the Events pane's
// «События этого окна» scope lists their events, and the object tree marks
// them (a mark clicked there snaps back, since a drawing's objects are
// authored, not added).
class VidiconDisplayNativeView : private VidiconDisplayNativeViewContext,
                                 public Controller,
                                 private ContentsModel {
 public:
  explicit VidiconDisplayNativeView(VidiconDisplayNativeViewContext&& context);
  virtual ~VidiconDisplayNativeView();

  // Controller
  virtual std::unique_ptr<UiView> Init(
      const WindowDefinition& definition) override;
  virtual void Save(WindowDefinition& definition) override;
  virtual SelectionModel* GetSelectionModel() override { return &selection_; }
  virtual ContentsModel* GetContentsModel() override { return this; }

  // Does what a click asks for: the first of `actions` there is anything to do
  // for. A press that acknowledges hides no link of the release.
  void RunFirstAction(const std::vector<DisplayAction>& actions);

  // Does what the display offers: opens a window. Rights and checks are those
  // of the window; a display's word gives none.
  void RunAction(const DisplayAction& action);

  // How long a window asked for may wait for its object to load.
  void set_window_timeout(std::chrono::milliseconds timeout) {
    window_timer_.setInterval(timeout);
  }

  // Shows the display's own items at `point` of the screen, above the menu of
  // the selected object.
  void ShowMenu(const scada::aui::Point& point,
                const std::vector<DisplayAction>& actions);

  // ContentsModel
  NodeIdSet GetContainedItems() const override { return objects_; }

 private:
  // Selects the object `data_source` names and gives it the shell's own
  // `command_id`, ID_WRITE or ID_WRITE_MANUAL, which opens a window; or says
  // why it cannot.
  void OpenObjectWindow(const std::string& data_source, unsigned command_id);

  // The rest of it, once `node`, the selected object, and its types are loaded:
  // the shell cannot tell before what the object allows.
  // `picked` and `request` are what was picked and the number of the request
  // as it was made.
  Awaitable<void> OpenWindowOf(NodeRef node,
                               std::vector<scada::NodeId> picked,
                               unsigned command_id,
                               int request);

  // How many times a window was asked for: only the last is answered.
  int window_request_ = 0;
  // Runs while the last one waits. An object of a server that is down loads
  // when it is back, and the window must not open by itself then.
  QTimer window_timer_;
  // The objects picked as it was asked for.
  std::vector<scada::NodeId> window_picked_;

  // Acknowledges the alarms of the object `data_source` names, or says that
  // this account may not. Does nothing when it has none.
  void Acknowledge(const std::string& data_source);

  // Whether there is anything `action` can be done to, and this account may: a
  // tag that was not found and a formula have no window, and an object without
  // an alarm nothing to acknowledge.
  bool IsActionAvailable(const DisplayAction& action) const;

  // Opens the display `file` names, relative to this one. Says so when it is no
  // Vidicon display or lies outside the public directory.
  void OpenLinkedDisplay(const std::string& file);

  void ShowError(std::u16string message);

  // Selects the object a clicked element is bound to: a tag's address, or in
  // a display without tags a shape name naming a node.
  void SelectDataSource(std::string_view data_source);

  void OnBlink(bool state);

  std::filesystem::path path_;

  // The display frame around the renderer.
  DisplayFrame* frame_ = nullptr;

  // The objects the drawing shows (every data source naming a node).
  NodeIdSet objects_;
  // The elements picked with Cmd/Ctrl-click, in order. A plain click replaces
  // them with one; two or more make a multiple selection, which the Inspector
  // lists — the role the frame's Measurements strip had until 2026-11-28.
  std::vector<scada::NodeId> picked_;

  SelectionModel selection_;

  // The renderer, owned by the frame. Null once the window destroyed it.
  QPointer<DisplayWidget> widget_;

  // The display's live bindings: every address its shapes' tags name.
  std::unique_ptr<DisplayLiveData> live_data_;

  // After `live_data_`, so it disconnects first.
  boost::signals2::scoped_connection blink_connection_;

  // Last, so that nothing under way outlives the rest.
  Cancelation cancelation_;
};
