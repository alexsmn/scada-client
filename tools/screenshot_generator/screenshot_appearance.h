#pragma once

namespace scada::screenshot_generator {

// Makes this process the active application. On cocoa a window draws its
// default button and focus ring in the accent colour only while its app is
// active, so a capture taken while the operator worked in another app showed
// every dialog's default button grey. macOS only; a no-op elsewhere.
#if defined(__APPLE__)
void ActivateApplicationForCapture();
#else
inline void ActivateApplicationForCapture() {}
#endif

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
