#include "Infrastructure/Bridges/NativeWindow.h"

#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#import <Cocoa/Cocoa.h>

// macOS's half of NativeWindow: the window's own full screen is a Space of
// its own, and an app in front may hide the menu bar and Dock.

namespace
{
    // Whether the window is in its full screen or on its way: AppKit sets the
    // mask when the window starts in and clears it once it is out.
    bool IsMarkedFullscreen(NSWindow* window)
    {
        return window != nil && ([window styleMask] & NSWindowStyleMaskFullScreen) != 0;
    }
}

namespace NativeWindow
{
    bool HasSystemFullscreen()
    {
        return true;
    }

    bool IsInSystemFullscreen(GLFWwindow* window)
    {
        return IsMarkedFullscreen(glfwGetCocoaWindow(window));
    }

    void SetSystemFullscreen(GLFWwindow* window, bool isWanted)
    {
        NSWindow* nativeWindow = glfwGetCocoaWindow(window);
        if (nativeWindow == nil || IsMarkedFullscreen(nativeWindow) == isWanted)
        {
            return;
        }
        // Only a window that may be made full screen has the toggle do
        // anything; GLFW marks only a resizable one so.
        [nativeWindow setCollectionBehavior:[nativeWindow collectionBehavior] |
                                            NSWindowCollectionBehaviorFullScreenPrimary];
        [nativeWindow toggleFullScreen:nil];
    }

    void HideMenuBarAndDock(bool isHidden)
    {
        // The two together: AppKit refuses a hidden menu bar with the Dock
        // shown. In the window's own full screen AppKit owns these and
        // refuses others, so nothing is asked of it then.
        for (NSWindow* window in [NSApp windows])
        {
            if (IsMarkedFullscreen(window))
            {
                return;
            }
        }
        NSApplicationPresentationOptions options =
            isHidden ? (NSApplicationPresentationHideDock | NSApplicationPresentationHideMenuBar)
                     : NSApplicationPresentationDefault;
        if ([NSApp presentationOptions] != options)
        {
            [NSApp setPresentationOptions:options];
        }
    }

    bool IsMenuBarHidden()
    {
        NSApplicationPresentationOptions options = [NSApp currentSystemPresentationOptions];
        return (options & (NSApplicationPresentationHideMenuBar | NSApplicationPresentationAutoHideMenuBar)) != 0;
    }

    float CornerRadius(GLFWwindow* window)
    {
        NSWindow* nativeWindow = glfwGetCocoaWindow(window);
        if (nativeWindow == nil || IsMarkedFullscreen(nativeWindow))
        {
            return 0.0f;
        }
        // AppKit publishes no corner radius, so it is read from the window's
        // private `_cornerRadius` when the window has one, as the editor's GUI
        // reads it for its own window. It changes with the window's
        // style and the system's version, which is why it is asked for rather
        // than written down; when it cannot be asked, 16 points stand in. The
        // system's corner is a continuous curve, which lies within half a
        // percent of the radius of the plain circle a glow draws.
        float radius = 16.0f;
        SEL cornerRadiusSelector = NSSelectorFromString(@"_cornerRadius");
        if ([nativeWindow respondsToSelector:cornerRadiusSelector])
        {
            id value = [nativeWindow valueForKey:@"_cornerRadius"];
            if ([value isKindOfClass:[NSNumber class]])
            {
                radius = [(NSNumber*)value floatValue];
            }
        }
        return radius;
    }

    bool TakeRawMouseMotion(double*, double*)
    {
        // Raw motion is not GLFW's here.
        return false;
    }
}
