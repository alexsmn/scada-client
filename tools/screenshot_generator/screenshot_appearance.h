#pragma once

class QCoreApplication;

namespace scada::screenshot_generator {

// A capture run must not disturb whoever works on the Mac meanwhile, yet the
// native macOS style draws only in real, active cocoa windows. So the windows
// are real but transparent, the process has no Dock icon and never becomes the
// active application, and AppKit is told, inside this process alone, that it is
// active and that the window being grabbed is its key window. macOS only;
// no-ops elsewhere.
#if defined(__APPLE__)
// Call before QApplication exists, once per process.
void HideCaptureWindows();
// Call for each QApplication, before it shows a window.
void HideWindowsOf(QCoreApplication& app);
// Makes the window behind `native_view` (a QWidget's winId() on cocoa) the one
// that Qt and AppKit take for the key window. Call it only while it is not.
void MakeKeyWindowForCapture(void* native_view);
// Whether AppKit draws the window behind `native_view` as the key window of the
// active application.
bool IsKeyWindowForCapture(void* native_view);
// Whether the window behind `native_view` can be neither seen nor clicked, and
// its process has no Dock icon.
bool IsHiddenFromScreen(void* native_view);
#else
inline void HideCaptureWindows() {}
inline void HideWindowsOf(QCoreApplication&) {}
inline void MakeKeyWindowForCapture(void*) {}
inline bool IsKeyWindowForCapture(void*) {
  return true;
}
inline bool IsHiddenFromScreen(void*) {
  return false;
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
