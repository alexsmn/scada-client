#include "screenshot_appearance.h"

#include "base/check.h"

#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QPlatformSurfaceEvent>
#include <QWindow>

#include <string>

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

namespace scada::screenshot_generator {

namespace {

// The window that answers for the key window; see HideCaptureWindows.
__weak NSWindow* g_key_window = nil;

// Replaces `selector` of `type` with `block`.
void Replace(Class type, SEL selector, id block) {
  Method method = class_getInstanceMethod(type, selector);
  base::Check(method, [&] {
    return std::string{"AppKit has no method "} + sel_getName(selector);
  });
  class_replaceMethod(type, selector, imp_implementationWithBlock(block),
                      method_getTypeEncoding(method));
}

// Makes every native window transparent, to the eye and to the mouse, as soon
// as it exists, before it is shown. grab() paints the widgets into a pixmap, so
// it does not see this.
class WindowHider : public QObject {
 public:
  using QObject::QObject;

  bool eventFilter(QObject* object, QEvent* event) override {
    if (event->type() == QEvent::PlatformSurface &&
        static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
            QPlatformSurfaceEvent::SurfaceCreated) {
      if (auto* window = qobject_cast<QWindow*>(object)) {
        window->setOpacity(0);
        ((__bridge NSView*)reinterpret_cast<void*>(window->winId()))
            .window.ignoresMouseEvents = YES;
      }
    }
    return false;
  }
};

}  // namespace

void HideCaptureWindows() {
  // Qt would otherwise make the process a foreground application: a Dock icon,
  // and the focus taken at launch.
  qputenv("QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM", "1");

  Replace([NSApplication class], @selector(isActive), ^BOOL(NSApplication*) {
    return YES;
  });
  // Qt sets this from the window's flags again and again, so NO is not let
  // through.
  SEL const set_ignores_mouse = @selector(setIgnoresMouseEvents:);
  auto* const set_ignores_mouse_original =
      reinterpret_cast<void (*)(NSWindow*, SEL, BOOL)>(
          [NSWindow instanceMethodForSelector:set_ignores_mouse]);
  Replace([NSWindow class], set_ignores_mouse, ^(NSWindow* window, BOOL) {
    set_ignores_mouse_original(window, set_ignores_mouse, YES);
  });
  // The underscored ones are AppKit's own, which its check boxes and radio
  // buttons ask for their accent. If a macOS release drops one, Replace stops
  // the run rather than let it publish grey check boxes.
  for (NSString* name in @[
         @"isKeyWindow", @"isMainWindow", @"hasKeyAppearance",
         @"_hasKeyAppearance", @"_hasActiveAppearance", @"_hasActiveControls"
       ]) {
    Replace([NSWindow class], NSSelectorFromString(name),
            ^BOOL(NSWindow* window) {
              return window == g_key_window;
            });
  }
}

void HideWindowsOf(QCoreApplication& app) {
  app.installEventFilter(new WindowHider{&app});
}

void MakeKeyWindowForCapture(void* native_view) {
  @autoreleasepool {
    NSWindow* const window = ((__bridge NSView*)native_view).window;
    if (!window)
      return;
    NSNotificationCenter* const center = [NSNotificationCenter defaultCenter];
    // The same window again: it was hidden meanwhile, so Qt has no active
    // window but still takes this one for focused, and ignores its becoming key
    // until it has resigned. Another window is not told that it resigned: Qt
    // would close the popup that a capture has open.
    if (window == g_key_window) {
      [center postNotificationName:NSWindowDidResignKeyNotification
                            object:window];
    }
    g_key_window = window;
    [center postNotificationName:NSWindowDidBecomeKeyNotification
                          object:window];
  }
}

bool IsKeyWindowForCapture(void* native_view) {
  @autoreleasepool {
    NSView* view = (__bridge NSView*)native_view;
    return NSApp.isActive && view && view.window && view.window.isKeyWindow;
  }
}

bool IsHiddenFromScreen(void* native_view) {
  @autoreleasepool {
    NSWindow* const window = ((__bridge NSView*)native_view).window;
    return window && window.alphaValue == 0 && window.ignoresMouseEvents &&
           NSApp.activationPolicy != NSApplicationActivationPolicyRegular;
  }
}

double MainScreenBackingScale() {
  @autoreleasepool {
    NSScreen* screen = [NSScreen mainScreen];
    return screen ? screen.backingScaleFactor : 1.0;
  }
}

}  // namespace scada::screenshot_generator
