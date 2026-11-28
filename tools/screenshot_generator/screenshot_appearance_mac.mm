#include "screenshot_appearance.h"

#import <AppKit/AppKit.h>

namespace scada::screenshot_generator {

double MainScreenBackingScale() {
  @autoreleasepool {
    NSScreen* screen = [NSScreen mainScreen];
    return screen ? screen.backingScaleFactor : 1.0;
  }
}

}  // namespace scada::screenshot_generator
