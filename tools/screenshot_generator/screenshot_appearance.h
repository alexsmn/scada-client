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

// Whether AppKit itself draws the native window behind `native_view` (a
// QWidget's winId() on cocoa) as the key window of the active application.
// Qt's own QApplication::activeWindow() can still name a window macOS has
// already taken key status from, so a grab checked against Qt alone published
// inactive chrome. macOS only; true elsewhere.
#if defined(__APPLE__)
bool IsKeyWindowForCapture(void* native_view);
#else
inline bool IsKeyWindowForCapture(void*) {
  return true;
}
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
