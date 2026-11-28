#pragma once

namespace scada::screenshot_generator {

// The main screen's backing scale factor (2 on a Retina display), readable
// before QApplication exists. macOS only; 1 elsewhere.
#if defined(__APPLE__)
double MainScreenBackingScale();
#else
inline double MainScreenBackingScale() {
  return 1.0;
}
#endif

}  // namespace scada::screenshot_generator
