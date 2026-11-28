#include "screenshot_appearance.h"

#import <AppKit/AppKit.h>

namespace scada::screenshot_generator {

void ActivateApplicationForCapture() {
  @autoreleasepool {
    // Not `-activate`: since macOS 14 that is cooperative and is refused once
    // another app holds activation, which is where every TEST_F after the
    // first starts — the fixture rebuilds QApplication per test, and closing
    // the last window hands activation away. The forcing form is deprecated
    // but still honoured, and a capture run is the one place forcing is right.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
  }
}

bool IsKeyWindowForCapture(void* native_view) {
  @autoreleasepool {
    NSView* view = (__bridge NSView*)native_view;
    return NSApp.isActive && view && view.window && view.window.isKeyWindow;
  }
}

double MainScreenBackingScale() {
  @autoreleasepool {
    NSScreen* screen = [NSScreen mainScreen];
    return screen ? screen.backingScaleFactor : 1.0;
  }
}

}  // namespace scada::screenshot_generator
