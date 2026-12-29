#include "inspector_capture.h"

#include "fixture_translation.h"
#include "screenshot_config.h"
#include "widget_capture.h"

#include "aui/translation.h"
#include "display_view/qt/display_widget.h"
#include "faceplate/faceplate_lookup.h"
#include "faceplate/qt/faceplate_selection_panel.h"
#include "inspector/qt/inspector_panel.h"
#include "scada/event.h"
#include "screenshot_wait.h"

#include <QString>

namespace {

using scada::screenshot_generator::FixtureText;

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

}  // namespace

void SaveInspectorEventScreenshot(const ScreenshotSpec& spec) {
  // A representative journal-row selection: a pending critical comms-loss
  // alarm, matching the fixture's seeded event 1008 — severity band pill,
  // message, event time at the frozen fixture clock, "— pending —" state and
  // the live Acknowledge + To-graph actions.
  InspectorPanel panel{
      InspectorPanelContext{.is_acknowledge_enabled = [] { return true; },
                            .is_go_to_source_enabled = [] { return true; }}};
  panel.ShowEvent(InspectorEventView{
      .source = QString::fromStdU16String(FixtureText(u"КП-03 МЭК-61850")),
      .node_id_text = QStringLiteral("TS.105"),
      .message = QString::fromStdU16String(FixtureText(u"КП-03: обрыв связи")),
      .severity = scada::kSeverityCritical,
      .time_text = QStringLiteral("16.04.2026 14:17:00"),
      .acknowledged_text =
          QString::fromStdU16String(FixtureText(u"— ожидает —")),
      .acknowledgeable = true,
      .source_available = true,
      // The lifecycle of a pending alarm that took a second to arrive.
      .timeline = {{.time = QStringLiteral("14:17:00"),
                    .text = QString::fromStdU16String(Translate("Raised"))},
                   {.time = QStringLiteral("14:17:01"),
                    .text = QString::fromStdU16String(
                        Translate("Received by the server"))},
                   {.time = QString{},
                    .text = QString::fromStdU16String(
                        Translate("Awaiting acknowledgement"))}}});
  SaveScreenshot(&panel, spec);
}

void SaveInspectorScreenshot(const ScreenshotSpec& spec) {
  // A representative analog signal selection: a live value with its configured
  // limit bands, currently above the Hi warning limit — so the capture shows
  // both the Measurements limits block and the marked breach that explains the
  // value's colouring: an amber (warning) readout with its «Выше уставки»
  // badge. The control action is disabled with its reason, which documents the
  // disabled affordance.
  InspectorPanel panel{InspectorPanelContext{}};
  panel.ShowElement(InspectorElementView{
      .title = QString::fromStdU16String(FixtureText(u"Напряжение Ua")),
      .node_id_text = QStringLiteral("TIT.723"),
      .value_text = QString::fromStdU16String(FixtureText(u"10,9 кВ")),
      .quality = scada::aui::Quality::kGood,
      // Before the fixture clock's 15:02, with the age the live panel adds.
      .updated_text = QStringLiteral("14:59:20"),
      .updated_age_text = Tr("%1 min ago").arg(2),
      // The last hour climbing out of the normal band towards the reading.
      .trend = {10.42, 10.45, 10.44, 10.48, 10.51, 10.50, 10.55, 10.58, 10.57,
                10.62, 10.66, 10.65, 10.71, 10.74, 10.79, 10.83, 10.82, 10.88,
                10.90},
      // The band labels go through Translate() exactly as the live panel does
      // (ShowElement takes them already rendered), so the capture shows the
      // shipped Russian wording rather than the English keys.
      .limits = {{.label = Tr("HiHi"),
                  .value = QString::fromStdU16String(FixtureText(u"11,5")),
                  .band = LimitBand::kHiHi},
                 {.label = Tr("Hi"),
                  .value = QString::fromStdU16String(FixtureText(u"10,8")),
                  .band = LimitBand::kHi,
                  .breached = true},
                 {.label = Tr("Lo"),
                  .value = QString::fromStdU16String(FixtureText(u"9,5")),
                  .band = LimitBand::kLo},
                 {.label = Tr("LoLo"),
                  .value = QString::fromStdU16String(FixtureText(u"9,0")),
                  .band = LimitBand::kLoLo}},
      .controllable = false,
      .control_reason = Tr("The signal has no output channel")});
  SaveScreenshot(&panel, spec);
}

void SaveInspectorFaceplateScreenshot(const ScreenshotSpec& spec) {
  // A running pump, selected by its alias, whose type has a faceplate. The
  // faceplate is the fixture the Designer's faceplate tool writes; it is
  // pointed at the pump exactly as the live section points it, and given the
  // reading its State address would deliver, so the pump draws running.
  InspectorPanel panel{InspectorPanelContext{}};
  panel.ShowElement(InspectorElementView{
      .title = QString::fromStdU16String(FixtureText(u"Насос 3")),
      .node_id_text = QStringLiteral("PS12.Pump3"),
      .value_text = QStringLiteral("1"),
      .quality = scada::aui::Quality::kGood,
      .updated_text = QStringLiteral("14:59:20"),
      .updated_age_text = Tr("%1 min ago").arg(2),
      .controllable = false,
      .control_reason = Tr("The signal has no output channel")});

  auto* faceplate = new DisplayWidget;
  faceplate->Open(GetDataFilePath().parent_path() / "fixtures" /
                  std::filesystem::path{kFaceplatesFolder} / "Pump.vds");
  faceplate->SetFaceplateParameter(kFaceplateParameter, "PS12.Pump3");
  faceplate->ShowReading({.data_source = "PS12.Pump3.State",
                          .value = 1.0,
                          .text = "1",
                          .quality = 0});
  panel.SetSectionApplies(
      panel.AddSection(Tr("Faceplate"), MakeFaceplateFrame(faceplate)), true);

  scada::screenshot_generator::PumpEventLoopFor(std::chrono::milliseconds(400));
  SaveScreenshot(&panel, spec);
}
