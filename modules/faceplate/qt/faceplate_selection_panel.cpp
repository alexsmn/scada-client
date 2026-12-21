#include "faceplate/qt/faceplate_selection_panel.h"

#include "aui/translation.h"
#include "controller/qt/selection_panel_registry.h"
#include "controller/selection_model.h"
#include "display_view/display_live_data.h"
#include "display_view/qt/display_widget.h"
#include "faceplate/faceplate_lookup.h"
#include "filesystem/file_util.h"
#include "node_service/node_ref.h"

#include <QBoxLayout>
#include <QWidget>

#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace {

// The Faceplates folder of the client's public files, or an empty path when
// the public directory is not configured (a test, a minimal context).
std::filesystem::path PublicFaceplatesDir() {
  try {
    return GetPublicFilePath(std::filesystem::path{kFaceplatesFolder});
  } catch (const std::exception&) {
    return {};
  }
}

}  // namespace

QWidget* MakeFaceplateFrame(DisplayWidget* display) {
  // The drawing stretches to its widget, so the widget keeps the page's
  // proportions, and is bounded so a square faceplate does not take the
  // Inspector's whole height; the frame centres it in the column.
  display->set_keep_aspect(true);
  // Drawn on the panel's own background rather than a white page.
  display->set_transparent_page(true);
  display->setMaximumWidth(display->fontMetrics().lineSpacing() * 12);
  auto* frame = new QWidget;
  auto* layout = new QHBoxLayout{frame};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addStretch();
  layout->addWidget(display, 1);
  layout->addStretch();
  return frame;
}

namespace {

// Shows the faceplate of the selected object's type in a DisplayWidget, and
// keeps it live through DisplayLiveData.
class FaceplateSelectionPanel final : public SelectionPanel {
 public:
  explicit FaceplateSelectionPanel(
      std::function<std::filesystem::path()> faceplates_dir)
      : faceplates_dir_{std::move(faceplates_dir)},
        display_{new DisplayWidget},
        frame_{MakeFaceplateFrame(display_)} {
    display_->setObjectName(QStringLiteral("FaceplateDisplay"));
  }

  std::string object_name() const override { return "FaceplateDock"; }
  std::u16string title() const override { return Translate("Faceplate"); }
  QWidget& widget() override { return *frame_; }

  bool ShowSelection(const SelectionModel* selection) override {
    if (!selection || selection->empty() || selection->multiple())
      return Clear();
    const NodeRef& node = selection->node();
    if (!node || node.node_id().is_null())
      return Clear();
    const NodeRef type = node.type_definition();
    if (!type)
      return Clear();
    const std::optional<std::filesystem::path> file =
        FindFaceplateFile(faceplates_dir_(), type.browse_name().name());
    if (!file)
      return Clear();
    if (shown_ && shown_->node_id == node.node_id() && shown_->file == *file)
      return true;

    live_.reset();
    shown_.reset();
    if (!display_->Open(*file))
      return Clear();
    // A faceplate this runtime cannot point at the object would show some
    // other object's values, so it is not shown at all.
    if (display_->SetFaceplateParameter(kFaceplateParameter,
                                        FaceplateParameterValue(node)) == 0) {
      return Clear();
    }
    DisplayWidget* display = display_;
    live_ = std::make_unique<DisplayLiveData>(
        selection->timed_data_service(), display_->DataSources(),
        [display](const DisplayDataSourceReading& reading) {
          display->ShowReading(reading);
          display->SetAlarmMarked(reading.data_source, reading.alerting);
        });
    shown_ = Shown{.node_id = node.node_id(), .file = *file};
    return true;
  }

 private:
  // What the section shows, so a repeated selection does not reopen it.
  struct Shown {
    scada::NodeId node_id;
    std::filesystem::path file;
  };

  bool Clear() {
    live_.reset();
    shown_.reset();
    return false;
  }

  const std::function<std::filesystem::path()> faceplates_dir_;
  // Owned by frame_, which Qt parenting owns once the window hosts it
  // (SelectionPanel::widget).
  DisplayWidget* const display_;
  QWidget* const frame_;
  std::unique_ptr<DisplayLiveData> live_;
  std::optional<Shown> shown_;
};

std::unique_ptr<SelectionPanel> CreatePanel(const SelectionPanelContext&) {
  return MakeFaceplateSelectionPanel(&PublicFaceplatesDir);
}

}  // namespace

std::unique_ptr<SelectionPanel> MakeFaceplateSelectionPanel(
    std::function<std::filesystem::path()> faceplates_dir) {
  return std::make_unique<FaceplateSelectionPanel>(std::move(faceplates_dir));
}

void RegisterFaceplateSelectionPanel(SelectionPanelRegistry& registry) {
  registry.Register(&CreatePanel);
}
