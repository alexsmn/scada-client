#include "display_capture.h"

#include "capture_writer.h"
#include "publish_guard.h"
#include "screenshot_config.h"
#include "screenshot_output.h"
#include "screenshot_wait.h"
#include "widget_capture.h"

#include "display_frame/qt/display_frame.h"
#include "display_view/display_runtime.h"
#include "display_view/qt/display_widget.h"
#include "model/node_id_util.h"
#include "node_service/node_service.h"

#include <QApplication>
#include <QPixmap>
#include <QString>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

// The display document to render, resolved from the manifest's `display.path`
// (relative to the fixture directory, next to screenshot_data.json).
std::filesystem::path FixturePath(const boost::json::value& json) {
  std::string rel = "fixtures/north-substation.vds";
  if (const auto* display = json.as_object().if_contains("display")) {
    if (const auto* path = display->as_object().if_contains("path"))
      rel = std::string(path->as_string());
  }
  std::filesystem::path result{rel};
  if (result.is_relative())
    result = GetDataFilePath().parent_path() / result;
  return result;
}

}  // namespace

void SaveDisplayScreenshot(const ScreenshotSpec& spec,
                           AnyExecutor executor,
                           const boost::json::value& json,
                           TimedDataService& timed_data_service,
                           NodeEventProvider& node_event_provider,
                           NodeService& node_service) {
  CapturePublishGuard publish_guard{spec.filename};

  // **The precondition, stated rather than assumed.** Since ADR 0013 the
  // schematic is drawn by a display runtime loaded at run time, and a client
  // configured without one is a SUPPORTED state: `DisplayWidget` lays out
  // perfectly and draws "there is no display runtime" over an empty page. That
  // is a valid PNG of a missing dependency, and nothing downstream can tell it
  // from a real render — right dimensions, right layout, no empty-surface
  // tell, which is exactly the case `publish_guard.h` says no dimension or
  // layout check can catch.
  //
  // So it FAILED OPEN: `client/`'s configure leaves
  // `SCADA_DISPLAY_RUNTIME_LIBRARY` empty by default, the generator exited 0,
  // and a routine full pass overwrote the tracked capture with the placeholder
  // — 402107 differing pixels — unless a human happened to look at the image
  // (backlog 814).
  //
  // SKIP rather than fail, and the distinction is ADR 0013's: a client with no
  // runtime beside it must build and pass its own suite, because that is the
  // state a stranger who cloned the public repository is in, and `display` is
  // never published. A hard failure here would make an optional dependency a
  // test requirement and turn the client's own CI red for a supported
  // configuration. What matters for 814 is that nothing is WRITTEN — the
  // tracked capture keeps its bytes, the skip is visible in the run, and
  // `check_screenshots.py` reads this skip from the gtest report and lists the
  // row as skipped rather than failing it (`SKIPPABLE_CAPTURE_TESTS`).
  if (!DisplayRuntime::Get()) {
    GTEST_SKIP()
        << spec.filename
        << " renders through the display runtime, and none "
           "was loaded: "
        << DisplayRuntime::unavailable_reason()
        << "\nThe tracked capture was left alone rather than overwritten with "
           "the placeholder. To produce it, build the `display` product and "
           "configure the client with"
           "\n  -DSCADA_DISPLAY_RUNTIME_LIBRARY=<display>/build/ninja/bin/"
           "<Config>/libdisplay_runtime.<so|dylib|dll>"
           "\nor set SCADA_DISPLAY_RUNTIME in the environment.";
  }

  // The DisplayFrame reparents (owns) the renderer, so the frame is the single
  // owning widget we render and delete.
  auto* diagram = new DisplayWidget;
  diagram->Open(FixturePath(json), DisplayDocumentKind::kAuto);

  // The frame is the drawing and its toolbar only: the bay strips it carried
  // until 2026-11-28 moved to the Inspector and the Events pane
  // (docs/client/ux/view-detail-consolidation.md, slice 3).
  QWidget* frame =
      WrapDisplayInFrame(diagram, diagram->title(), DisplayFrameContext{});
  std::unique_ptr<QWidget> owner{frame};

  frame->setFixedSize(spec.width, spec.height);
  frame->show();
  // Let the renderer settle its first paint before the grab.
  scada::screenshot_generator::PumpEventLoopFor(std::chrono::milliseconds(400));

  QPixmap pixmap = GrabWhenSettled(frame);
  auto output_path = OutputPathFor(spec.filename);
  if (!publish_guard.ShouldPublish())
    return;

  WriteCapture(pixmap.toImage(), output_path);
}
