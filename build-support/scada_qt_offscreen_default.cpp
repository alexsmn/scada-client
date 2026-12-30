// Applies scada_qt_offscreen_platform.h's default before main().
//
// scada_qt_import_offscreen_platform_into_tests() (ScadaProductBase.cmake)
// compiles this file into every test executable, whatever its entry point. A
// test linked with GoogleTest's own main used to miss the default: every case
// of display_modus_tests that made a QApplication put a Dock icon on the
// developer's screen and took the focus (measured on macOS 2026-12-29).

#include "scada_qt_offscreen_platform.h"

#if !defined(_WIN32)

namespace {

// A constructor function, not a static object: it leaves nothing to destroy at
// exit, and an object file named on the link line is never dropped.
[[gnu::constructor]] void ApplyOffscreenDefault() {
  scada::qt_test::DefaultToOffscreenPlatform();
}

}  // namespace

#endif
