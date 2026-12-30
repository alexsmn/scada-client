#pragma once

#include "aui/severity_colors.h"
#include "services/limit_band.h"

#include <QColor>
#include <QIcon>
#include <QString>
#include <QWidget>

#include <chrono>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace scada {
class NodeId;
}  // namespace scada
class NodeRef;
class SelectionModel;
class TimedDataSpec;
class QGridLayout;
class QLabel;
class QVBoxLayout;
class QPushButton;
class QScrollArea;
class QStackedWidget;

// One configured limit band in the Measurements section.
struct InspectorLimitRow {
  // The band's short name, already translated ("HiHi", "Lo", …).
  QString label;
  // The limit, formatted with the node's own value format.
  QString value;
  // Which band this row is the limit of. A breached row takes this band's own
  // severity (amber for Hi/Lo, red for HiHi/LoLo), and so do the readout and
  // the breach badge above it.
  LimitBand band = LimitBand::kNormal;
  // Whether the current value sits in this band — the row the operator needs
  // to see when a value is coloured.
  bool breached = false;
};

// The alarm severity of a value sitting in `band`: a warning for Hi/Lo,
// critical for HiHi/LoLo, none inside the normal band. The same coarse levels
// the event journal colours by, so a limit breach reads in the one severity
// ramp (docs/client/ux/principles.md §5).
scada::aui::SeverityLevel LimitBreachSeverity(LimitBand band);

// The breach badge's words for `band` («Выше уставки», «Ниже аварийной
// уставки», …), already translated; empty inside the normal band. The badge is
// the breach's non-colour cue (principles §5).
QString LimitBreachText(LimitBand band);

// The breach badge in full: the arrow, the words, and the limit's own value
// («▲ Выше уставки 10,8»), so it says which setpoint was crossed. Empty when
// no row is breached.
QString LimitBreachBadgeText(const std::vector<InspectorLimitRow>& limits);

// How long ago a value changed, in the Inspector's words: «только что» under
// a minute, then whole minutes, hours and days («5 мин назад»). Empty for a
// negative age (a clock ahead of this one).
QString FormatUpdatedAge(std::chrono::seconds age);

// The band the readout is out of, read off the rows: the breached row's band,
// or kNormal when no row is breached.
LimitBand BreachedLimitBand(const std::vector<InspectorLimitRow>& limits);

// One step of the selected event's lifecycle in the alarm card's History
// section.
struct InspectorTimelineRow {
  // The step's time, or empty for a step that has not happened yet.
  QString time;
  // The step's translated label.
  QString text;
};

// The alarm card's contents, for a journal-event selection.
struct InspectorEventView {
  QString source;
  QString node_id_text;
  QString message;
  unsigned severity = 0;
  QString time_text;
  QString acknowledged_text;
  bool acknowledgeable = false;
  bool source_available = false;
  // The event's lifecycle, oldest step first. Empty hides the section.
  std::vector<InspectorTimelineRow> timeline;
};

// One view the Inspector's subject can be opened in — one button of the Open
// section's grid, matching `.opengrid .obtn` on
// docs/product/ui-mockups/screens/summary.html.
struct InspectorOpenAction {
  // The open command's own title, verbatim: "Graph", "Display", "Table",
  // "Group Table", "Data", "Events" or "Summary"
  // (docs/product/ui-mockups/authoring.md 4b "Opening a view"). The section
  // must not invent an eighth, which is why the host reads these out of the
  // command registry rather than the panel spelling them here.
  QString title;
  // The command's own icon, or a null icon for one that registers none
  // (`Group Table` does not). The host loads it: resource ids are not
  // something this panel reaches into.
  QIcon icon;
  // The command this button runs. Opaque to the panel, which hands it back to
  // InspectorPanelContext::on_open unchanged.
  unsigned command_id = 0;
};

// The element card's contents. Grouped into a struct rather than a positional
// parameter list so the widget tests and the capture can fill exactly the
// parts they exercise.
struct InspectorElementView {
  QString title;
  QString node_id_text;
  QString value_text;
  // The value's quality band (`DataQualityFor` in services/data_quality.h, the
  // mapping the table and the Explorer dot share). std::nullopt -- the default
  // -- means nothing was delivered, so a card filled without a live spec
  // cannot claim good quality for a readout it never received.
  std::optional<scada::aui::Quality> quality;
  QString updated_text;
  // How long ago the value last changed («2 мин назад»), beside the time, so
  // a stale reading reads as stale (UX audit 2026-11-25, item 5.3). Empty
  // shows the time alone.
  QString updated_age_text;
  // The last hour's numeric samples, oldest first, drawn as a sparkline under
  // the readout. Fewer than two hides it.
  std::vector<double> trend;
  // The node's configured limit bands, most severe first. Empty when the node
  // configures none, which hides the limits block entirely.
  std::vector<InspectorLimitRow> limits;
  // The views this subject can be opened in, in the order the commands are
  // registered. Only the ones available for the subject: availability is not
  // uniform — all seven need a non-empty selection and two of them also need
  // a connected item — so a short list is a healthy state rather than an
  // omission, and an empty one hides the section entirely.
  std::vector<InspectorOpenAction> open_actions;
  bool controllable = false;
  // Why control is unavailable, shown under the disabled Control button.
  // Empty when control is available, or when the reason is not known.
  QString control_reason;
  // What «Control…» leads to for this object -- two stages or one, with or
  // without confirmation -- shown under the enabled button. Empty falls back
  // to a sentence true of every object (backlog 1074).
  QString control_hint;
};

// The plotted-series section's contents, for a selection made in a chart view.
// Everything the old in-tab series panel also showed — identity, limit bands,
// node and quality — the element card above it already renders from the
// selection, so this carries only what is not derivable from the node: how the
// series is drawn.
struct InspectorSeriesView {
  // The colour the series is plotted in; the matching palette swatch is ringed.
  QColor color;
  // Read-outs, not controls: the operator toggles these through the chart's own
  // commands, and the section reports what they currently are.
  bool own_pane = false;
  bool dots = false;
  bool stepped = false;
};

// Action wiring for the Inspector panel.
struct InspectorPanelContext {
  // Triggers the selection-scoped control/write command, which opens the
  // Control dialog. Wired by the host to ExecuteCommand(ID_WRITE).
  std::function<void()> on_control;
  // Whether the control command is currently enabled for the active selection.
  std::function<bool()> is_control_enabled;
  // Why control is unavailable, asked only while it is. The host answers
  // because it owns the command resolution and the session; the panel just
  // renders the sentence.
  std::function<QString()> control_reason;
  // What «Control…» leads to for `node`, asked only while control is
  // available. The host answers because the session (a foreign server writes
  // in one stage) and the profile's confirmation setting are its own; it
  // reads the rule the Control dialog applies (`IsTwoStagedControl`).
  // Unwired, the hint says only what is true of every object.
  std::function<QString(const NodeRef& node)> control_hint;
  // Acknowledges the selected journal event — the journal's own command
  // (the host wires ExecuteCommand(ID_ACKNOWLEDGE_CURRENT) through the
  // shell's command resolution).
  std::function<void()> on_acknowledge;
  // Whether acknowledging is currently possible for the active selection.
  std::function<bool()> is_acknowledge_enabled;
  // Opens the selected event's source in a graph — the selection-scoped
  // ID_OPEN_GRAPH command over the event's source node.
  std::function<void()> on_go_to_source;
  // Whether the source can be opened (the source node resolved and the graph
  // command accepts the selection).
  std::function<bool()> is_go_to_source_enabled;
  // Makes the selected node's limit bands readable, then calls `redraw`.
  //
  // The panel asks rather than fetching: the bands live on the node's property
  // children, which a selection never makes resident (see FetchLimitBands in
  // services/limit_band.h), and the fetch needs the host's executor.
  // Unwired, the Measurements block simply stays hidden — which is what every
  // operator selection produced until this existed.
  std::function<void(const NodeRef& node, std::function<void()> redraw)>
      load_limits;
  // The views the Inspector's current subject can be opened in — the seven
  // CATEGORY_OPEN selection commands, filtered to the ones that accept this
  // subject. Asked by ShowSelection each time the subject changes, because
  // availability is the host's to judge: it owns the command resolution.
  //
  // Unwired, the Open section simply stays hidden — the same contract
  // load_limits has, and what keeps the standalone captures unchanged.
  std::function<std::vector<InspectorOpenAction>()> open_actions;
  // Opens the view one of those buttons names, by the `command_id` its entry
  // carried. Resolved against the active selection by the host at click time,
  // exactly like on_control, so the panel holds no command handler.
  std::function<void(unsigned command_id)> on_open;
  // Recolours the plotted series the series section is showing. The host
  // resolves the active view's SeriesModel at call time, exactly as the command
  // handlers above are resolved, so the panel never holds a view pointer.
  std::function<void(QColor)> on_series_color_chosen;
};

// The reshell Inspector: a right-hand panel that reflects the active view's
// current selection — identity, live value + quality, and the control action —
// matching docs/product/ui-mockups/screens/substation-display.html.
//
// Selection flows in through ShowSelection(): a display element click selects a
// TimedDataSpec on the active view's SelectionModel, the main window routes the
// change here, and the panel shows the element's live value and offers control.
//
// Opt-in: the host builds this only under the reshell UX theme.
class QTimer;

class InspectorPanel : public QWidget {
  Q_OBJECT

 public:
  // At least the current card's own minimum width, so a narrow dock never
  // clips it; see the definition.
  QSize minimumSizeHint() const override;
  // Passes the card's change of width on to the dock.
  bool eventFilter(QObject* watched, QEvent* event) override;

  // Adds a section below the element card: `title` as its heading, then
  // `content`, which the panel takes over. A specialist panel a module
  // contributes (SelectionPanel) lives here rather than in a dock of its own,
  // so the column carries no tab bar
  // (docs/client/ux/view-detail-consolidation.md). Returns the section's index
  // for SetSectionApplies.
  int AddSection(const QString& title, QWidget* content);

  // Shows section `index`, or hides it. Called after each ShowSelection with
  // what the section's panel answered for the selection. A section shows under
  // the element card, or by itself for an element with no value of its own, as
  // a device; an event card hides it.
  void SetSectionApplies(int index, bool applies);

  explicit InspectorPanel(InspectorPanelContext context,
                          QWidget* parent = nullptr);
  ~InspectorPanel() override;

  // Reflects `selection`: empty → empty state; a data selection → the live
  // element readout. The panel copies the selection's (already-connected)
  // TimedDataSpec, so the value keeps ticking between selection changes.
  void ShowSelection(const SelectionModel& selection);

  // Clears to the empty state.
  void Clear();

  // Whether anything but the empty state is shown.
  bool HasContent() const;

  // Fills the element sections directly. This is the render primitive that
  // ShowSelection drives, and the seam the widget tests exercise.
  void ShowElement(const InspectorElementView& element);

  // Fills the alarm card for a journal-event selection. Render primitive
  // behind ShowSelection's event branch and the widget tests / capture.
  void ShowEvent(const InspectorEventView& event);

  // Shows or hides the plotted-series section of the element card. The host
  // calls this after ShowSelection with the active view's SeriesModel read out,
  // or with nullopt for a view that plots nothing — which is every view but the
  // chart, so the section is absent by default rather than empty.
  void ShowSeries(const std::optional<InspectorSeriesView>& series);

 private:
  QWidget* BuildEmptyState();
  QWidget* BuildElementView();
  QWidget* BuildEventView();
  // Re-reads spec_ (title/value/quality/updated) into the element view.
  void RefreshValue();
  // Rebuilds the limits block; hides it when the node configures no bands.
  void ShowLimits(const std::vector<InspectorLimitRow>& limits);
  // Builds the plotted-series section: the palette swatch row and the display
  // flags. Hidden until ShowSeries fills it.
  QWidget* BuildSeriesSection();
  // Builds the Open section: a section header over a three-column grid of
  // view buttons. Hidden until ShowOpenActions fills it.
  QWidget* BuildOpenSection();
  // Rebuilds the Open section's grid; hides it when the subject can be opened
  // in nothing (or when the host wired no open_actions at all).
  void ShowOpenActions(const std::vector<InspectorOpenAction>& actions);
  // Rebuilds the event card's History block.
  void ShowTimeline(const std::vector<InspectorTimelineRow>& timeline);

  InspectorPanelContext context_;

  // The panel's own copy of the selected node's live spec (shares the
  // underlying TimedData); its update_handler drives RefreshValue.
  std::unique_ptr<TimedDataSpec> spec_;

  // [0] empty state, [1] element view, [2] event (alarm) card.
  QStackedWidget* stack_ = nullptr;
  // Around `stack_`; minimumSizeHint() reads its scroll bar and frame.
  QScrollArea* scroll_ = nullptr;

  // The specialist sections below the card, in AddSection order.
  struct Section {
    QWidget* widget = nullptr;
    bool applies = false;
  };
  void UpdateSectionVisibility();
  QWidget* sections_ = nullptr;
  QVBoxLayout* sections_layout_ = nullptr;
  std::vector<Section> sections_list_;
  QLabel* title_ = nullptr;
  QLabel* subtitle_ = nullptr;
  QLabel* value_ = nullptr;
  QLabel* quality_ = nullptr;
  // The out-of-limit badge under the readout; hidden inside the normal band.
  QLabel* limit_badge_ = nullptr;
  QLabel* updated_ = nullptr;
  // Under the readout: the last hour of the value.
  class Sparkline;
  Sparkline* sparkline_ = nullptr;
  // A multiple selection: the objects' list in place of the readout.
  void ShowMultiple(const SelectionModel& selection);
  void SetMultipleMode(bool multiple);
  QWidget* multi_list_ = nullptr;
  QVBoxLayout* multi_list_layout_ = nullptr;
  std::vector<std::unique_ptr<TimedDataSpec>> multi_specs_;
  QWidget* hero_ = nullptr;
  QWidget* measurements_header_ = nullptr;
  QWidget* updated_row_ = nullptr;
  QWidget* control_header_ = nullptr;

  // After the pen swatches: the series' own colour when it is not a pen.
  QPushButton* series_own_swatch_ = nullptr;
  // Repaints the update age while an element is shown.
  QTimer* age_timer_ = nullptr;
  QPushButton* control_ = nullptr;
  // Describes what the Control button does. Hidden while control is
  // unavailable, where it would only advertise an action the operator cannot
  // take, directly above the reason it is blocked.
  QLabel* control_hint_ = nullptr;
  QLabel* control_reason_ = nullptr;
  // The limits block: a section header plus one row per configured band,
  // hidden wholesale when the node configures none.
  QWidget* limits_ = nullptr;
  // The block's own layout, kept from construction so the rebuild in
  // ShowLimits() never has to recover it through an unchecked cast.
  QVBoxLayout* limits_layout_ = nullptr;
  QLabel* limits_header_ = nullptr;

  // The plotted-series block: palette swatches plus the display flags, hidden
  // wholesale unless the active view supplies a series.
  QWidget* series_ = nullptr;
  QWidget* series_swatches_ = nullptr;
  QLabel* series_own_pane_ = nullptr;
  QLabel* series_dots_ = nullptr;
  QLabel* series_stepped_ = nullptr;

  // The Open block: a section header plus one button per view the subject can
  // be opened in, hidden wholesale when there are none.
  QWidget* open_ = nullptr;
  QGridLayout* open_grid_ = nullptr;

  // Event-card widgets.
  QLabel* event_title_ = nullptr;
  QLabel* event_subtitle_ = nullptr;
  QLabel* event_severity_ = nullptr;
  QLabel* event_message_ = nullptr;
  QLabel* event_time_ = nullptr;
  QLabel* event_acknowledged_ = nullptr;
  QPushButton* acknowledge_ = nullptr;
  QPushButton* go_to_source_ = nullptr;
  // The History block: a section header plus one row per lifecycle step,
  // hidden wholesale when there is nothing to show.
  QWidget* timeline_ = nullptr;
  QVBoxLayout* timeline_layout_ = nullptr;  // as limits_layout_
};
