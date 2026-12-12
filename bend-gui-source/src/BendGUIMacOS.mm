#include "BendGUI.h"

#ifdef __APPLE__
#define GLFW_EXPOSE_NATIVE_COCOA
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>
#include <iostream>
#include <cmath>
#include <algorithm>

@interface BendGUIHoverButton : NSButton
@end

@implementation BendGUIHoverButton
- (void)resetCursorRects {
    [super resetCursorRects];
    [self addCursorRect:[self bounds] cursor:[NSCursor pointingHandCursor]];
}
@end

@interface BendGUIToolbarDelegate : NSObject <NSToolbarDelegate>
@property (nonatomic, assign) const std::vector<BendGUI::NativeToolbarItem>* items;
@end

@implementation BendGUIToolbarDelegate

- (void)itemClicked:(id)sender {
    NSButton* button = (NSButton*)sender;
    NSString* identifier = button.identifier;
    if (identifier && _items) {
        for (const auto& item : *_items) {
            if (item.identifier == [identifier UTF8String] && item.onClick) {
                item.onClick();
                break;
            }
        }
    }
}

- (NSArray<NSToolbarItemIdentifier> *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar {
    NSMutableArray<NSToolbarItemIdentifier> *allowed = [NSMutableArray array];
    if (_items) {
        for (const auto& item : *_items) {
            if (item.isFlexibleSpace) {
                [allowed addObject:NSToolbarFlexibleSpaceItemIdentifier];
            } else {
                [allowed addObject:[NSString stringWithUTF8String:item.identifier.c_str()]];
            }
        }
    }
    return allowed;
}

- (NSArray<NSToolbarItemIdentifier> *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar {
    return [self toolbarAllowedItemIdentifiers:toolbar];
}

- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar itemForItemIdentifier:(NSToolbarItemIdentifier)itemIdentifier willBeInsertedIntoToolbar:(BOOL)flag {
    if (!self.items) return nil;
    
    for (const auto& itemDef : *self.items) {
        if (!itemDef.isFlexibleSpace && itemDef.identifier == [itemIdentifier UTF8String]) {
            NSToolbarItem *item = [[NSToolbarItem alloc] initWithItemIdentifier:itemIdentifier];
            NSImage *img = nil;
            if (@available(macOS 11.0, *)) {
                img = [NSImage imageWithSystemSymbolName:[NSString stringWithUTF8String:itemDef.systemSymbol.c_str()] accessibilityDescription:nil];
                if (img == nil) {
                    img = [NSImage imageNamed:NSImageNameActionTemplate]; // Fallback
                } else {
                    img.size = NSMakeSize(16, 15); // Adjust symbol size roughly
                }
            } else {
                img = [NSImage imageNamed:NSImageNameActionTemplate];
            }
            
            BendGUIHoverButton *button = [BendGUIHoverButton buttonWithImage:img target:self action:@selector(itemClicked:)];
            button.identifier = itemIdentifier;
            button.bezelStyle = NSBezelStyleTexturedRounded;
            button.showsBorderOnlyWhileMouseInside = YES;
            
            if (!itemDef.tooltip.empty()) {
                button.toolTip = [NSString stringWithUTF8String:itemDef.tooltip.c_str()];
            }
            
            item.view = button;
            return item;
        }
    }
    
    // For flexible space, etc.
    return nil;
}

@end

static BendGUIToolbarDelegate* g_toolbarDelegate = nil;
static std::vector<BendGUI::NativeToolbarItem> g_toolbarItems;

namespace BendGUI {

// The latest left press the app was sent, seen before GLFW's view takes it,
// since GLFW keeps only that a button went down.
static id g_leftPressMonitor = nil;
static NSInteger g_leftPressClickCount = 0;
static NSTimeInterval g_leftPressTime = 0.0;

static void WatchLeftPresses()
{
    if (g_leftPressMonitor != nil)
    {
        return;
    }
    g_leftPressMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown
                                                               handler:^NSEvent*(NSEvent* event)
    {
        g_leftPressClickCount = event.clickCount;
        g_leftPressTime = event.timestamp;
        return event;
    }];
}

void InitNativeMacOSWindow(void* window, const std::vector<NativeToolbarItem>& items, glm::vec4 defaultBgColor) {
    id winId = glfwGetCocoaWindow((GLFWwindow*)window);
    NSWindow* nswin = (NSWindow*)winId;
    
    if (!g_toolbarDelegate) {
        g_toolbarDelegate = [[BendGUIToolbarDelegate alloc] init];
    }
    
    g_toolbarItems = items;
    g_toolbarDelegate.items = &g_toolbarItems;
    
    NSToolbar *toolbar = [[NSToolbar alloc] initWithIdentifier:@"MainToolbar"];
    toolbar.delegate = g_toolbarDelegate;
    toolbar.displayMode = NSToolbarDisplayModeIconOnly;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    toolbar.showsBaselineSeparator = NO;
#pragma clang diagnostic pop

    nswin.toolbar = toolbar;
    
    if (@available(macOS 11.0, *)) {
        nswin.toolbarStyle = NSWindowToolbarStyleUnified; // Centers title, pushes left items to the absolute left edge
    }
    nswin.styleMask |= NSWindowStyleMaskFullSizeContentView;
    nswin.titlebarAppearsTransparent = YES;
    nswin.titleVisibility = NSWindowTitleHidden;
    WatchLeftPresses();
    nswin.backgroundColor = [NSColor colorWithSRGBRed:defaultBgColor.r green:defaultBgColor.g blue:defaultBgColor.b alpha:defaultBgColor.a];
}

bool IsSystemDark()
{
    NSAppearanceName match = [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    return [match isEqualToString:NSAppearanceNameDarkAqua];
}

void SetNativeWindowColors(void* window, glm::vec4 backgroundColor, bool isDark)
{
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    nswin.backgroundColor = [NSColor colorWithSRGBRed:backgroundColor.r green:backgroundColor.g blue:backgroundColor.b alpha:backgroundColor.a];
    nswin.appearance = [NSAppearance appearanceNamed:(isDark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua)];
}

void UpdateToolbarItemIcon(void* window, const std::string& identifier, const std::string& newIcon) {
    id winId = glfwGetCocoaWindow((GLFWwindow*)window);
    NSWindow* nswin = (NSWindow*)winId;
    NSToolbar* toolbar = nswin.toolbar;

    for (auto& item : g_toolbarItems) {
        if (item.identifier == identifier) {
            item.systemSymbol = newIcon;
            break;
        }
    }

    NSString* nsIdentifier = [NSString stringWithUTF8String:identifier.c_str()];
    for (NSToolbarItem* item in toolbar.items) {
        if ([item.itemIdentifier isEqualToString:nsIdentifier]) {
            if ([item.view isKindOfClass:[NSButton class]]) {
                NSButton* btn = (NSButton*)item.view;
                if (@available(macOS 11.0, *)) {
                    NSImage* nextImg = [NSImage imageWithSystemSymbolName:[NSString stringWithUTF8String:newIcon.c_str()] accessibilityDescription:nil];
                    if (nextImg != nil) {
                        nextImg.size = NSMakeSize(16, 15);
                        btn.image = nextImg;
                    }
                }
            }
            break;
        }
    }
}

void StartWindowDrag(void* window) {
    id winId = glfwGetCocoaWindow((GLFWwindow*)window);
    NSWindow* nswin = (NSWindow*)winId;
    
    NSEvent *fakeEvent = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
                                            location:[nswin mouseLocationOutsideOfEventStream]
                                       modifierFlags:0
                                           timestamp:[NSProcessInfo processInfo].systemUptime
                                        windowNumber:[nswin windowNumber]
                                             context:nil
                                         eventNumber:0
                                          clickCount:1
                                            pressure:1.0];
    [nswin performWindowDragWithEvent:fakeEvent];
}

void ActOnTitleBarDoubleClick(void* window)
{
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    if (nswin == nil || (nswin.styleMask & NSWindowStyleMaskFullScreen) != 0)
    {
        return;
    }

    // "Maximize" is the setting's Zoom and "Fill" its Fill; Fill's tiling has
    // no public call, so it zooms too, which on most windows fills the screen
    // the same way. An unset key means the system's default, Zoom.
    NSString* action = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleActionOnDoubleClick"];
    if ([action isEqualToString:@"None"])
    {
        return;
    }
    // Both animate, and the animation runs its own loop on the main thread,
    // asking the app to redraw the window at each size it passes through. It
    // is run after the frame that asked for it, from the event poll, the way
    // a drag of the window's edge is: from inside a frame, every redraw it
    // asks for would find that frame still drawing and leave the window black.
    bool isMinimize = [action isEqualToString:@"Minimize"];
    dispatch_async(dispatch_get_main_queue(), ^
    {
        if (isMinimize)
        {
            [nswin performMiniaturize:nil];
        }
        else
        {
            [nswin zoom:nil];
        }
    });
}

int GetLeftPressClickCount()
{
    // A press is read the frame it lands, so one older than a few frames is
    // not the press being asked about.
    const NSTimeInterval freshSeconds = 0.25;
    if (g_leftPressMonitor == nil || [NSProcessInfo processInfo].systemUptime - g_leftPressTime > freshSeconds)
    {
        return 0;
    }
    return (int)g_leftPressClickCount;
}

Corner GetWindowCorner(void* window)
{
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    if (nswin == nil || (nswin.styleMask & NSWindowStyleMaskFullScreen) != 0)
    {
        return SmoothCorner(0.0f);
    }

    // AppKit publishes no corner radius, so it is read from the window's
    // private `_cornerRadius` when the window has one. It changes with the
    // window's style and the system version (16 points for this editor's
    // unified-toolbar window on macOS 27), which is why it is asked for
    // rather than written down. When it cannot be asked, that 16 stands in.
    float systemRadius = 16.0f;
    SEL cornerRadiusSelector = NSSelectorFromString(@"_cornerRadius");
    if ([nswin respondsToSelector:cornerRadiusSelector])
    {
        id value = [nswin valueForKey:@"_cornerRadius"];
        if ([value isKindOfClass:[NSNumber class]])
        {
            systemRadius = [(NSNumber*)value floatValue];
        }
    }

    // The system's corner is its continuous curve: as Flutter measured
    // SwiftUI's `.continuous` RoundedRectangle, an arc of 0.974 of the named
    // radius whose eased ends leave the straight edges 1.15 radii from the
    // corner, which lies within half a percent of the radius of a plain
    // circle. A Smooth corner of the system's radius at a smoothing of 0.2
    // lies within 0.4 % of the radius of that curve along its whole length
    // (0.07 points here); the superellipse that stood in before, at 1.84
    // times the radius so the two met on the diagonal, strayed 2.4 % of it.
    const float systemCornerSmoothing = 0.2f;
    return SmoothCorner(systemRadius, systemCornerSmoothing);
}

// The size a drag of the window's edge should take, from AppKit's proposal:
// SetWindowResizeSnap's function is shown it as content points and may move
// it. Only a drag by the user's hand is snapped (`inLiveResize`): a frame set
// by code — the system tiling the window, GLFW sizing it — is taken as given,
// and so is a size below the window's minimum.
static BendGUI::WindowResizeSnap g_windowResizeSnap;

static NSSize SnapProposedFrameSize(NSWindow* sender, NSSize frameSize)
{
    if (!g_windowResizeSnap || !sender.inLiveResize || (sender.styleMask & NSWindowStyleMaskFullScreen) != 0)
    {
        return frameSize;
    }

    NSSize proposedContent = [sender contentRectForFrameRect:NSMakeRect(0, 0, frameSize.width, frameSize.height)].size;
    NSSize currentContent = [sender contentRectForFrameRect:sender.frame].size;
    float width = static_cast<float>(proposedContent.width);
    float height = static_cast<float>(proposedContent.height);
    bool widthMoved = (proposedContent.width != currentContent.width);
    bool heightMoved = (proposedContent.height != currentContent.height);
    if (!widthMoved && !heightMoved)
    {
        return frameSize;
    }

    g_windowResizeSnap(width, height, widthMoved, heightMoved);

    NSSize minimum = sender.contentMinSize;
    if (width < minimum.width || height < minimum.height)
    {
        return frameSize;
    }
    return [sender frameRectForContentRect:NSMakeRect(0, 0, width, height)].size;
}

void SetWindowResizeSnap(void* window, WindowResizeSnap snap)
{
    g_windowResizeSnap = std::move(snap);
    if (!g_windowResizeSnap)
    {
        return;
    }

    // GLFW owns the window's delegate and answers windowWillResize:toSize:
    // nowhere, so the method is added to its class rather than the delegate
    // replaced, which would take GLFW's own resize and close handling with
    // it. Once per class: the method reads the function above, which a later
    // call only swaps.
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    id delegate = nswin.delegate;
    if (delegate == nil)
    {
        std::cout << "[BendGUI] The window has no delegate; resizing will not snap." << std::endl;
        return;
    }
    Class delegateClass = [delegate class];
    SEL willResize = @selector(windowWillResize:toSize:);
    if (class_getInstanceMethod(delegateClass, willResize) != nullptr)
    {
        return;
    }
    struct objc_method_description description = protocol_getMethodDescription(@protocol(NSWindowDelegate), willResize, NO, YES);
    IMP implementation = imp_implementationWithBlock(^NSSize(id, NSWindow* sender, NSSize frameSize)
    {
        return SnapProposedFrameSize(sender, frameSize);
    });
    if (description.types == nullptr || !class_addMethod(delegateClass, willResize, implementation, description.types))
    {
        std::cout << "[BendGUI] Could not add windowWillResize:toSize: to the window's delegate; resizing will not snap." << std::endl;
    }
}

// AppKit lays the window buttons out again whenever the title bar changes —
// a resize, a change of key window, leaving full screen, or a layout pass of
// its own that no window notification announces — so the centre is kept here
// and put back whenever a button's frame moves, and after each of those.
static float g_windowButtonsCentre = 0.0f;
// How far apart AppKit stands the buttons, centre to centre, read from its own
// layout before the first move, so they keep the system's spacing.
static CGFloat g_windowButtonsPitch = 0.0f;

// Answers whether any button had to be moved.
static bool PlaceWindowButtons(NSWindow* nswin)
{
    bool movedAny = false;
    if (g_windowButtonsCentre <= 0.0f || (nswin.styleMask & NSWindowStyleMaskFullScreen) != 0)
    {
        return movedAny;
    }

    NSWindowButton buttonKinds[] = {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
    for (int buttonIndex = 0; buttonIndex < 3; ++buttonIndex)
    {
        NSButton* button = [nswin standardWindowButton:buttonKinds[buttonIndex]];
        NSView* titlebarView = button.superview;
        if (button == nil || titlebarView == nil)
        {
            continue;
        }

        // The title bar view is not flipped: y counts up from its bottom. The
        // position is rounded to the display's pixels rather than to points,
        // so a half-point centre lands where it is asked on a Retina display.
        // The close button's centre is as far in from the window's left as it
        // is down from the top, a point further right, and the others
        // follow it at the system's pitch.
        const CGFloat rightwardNudge = 1.0;
        NSRect frame = button.frame;
        CGFloat centreFromBottom = titlebarView.isFlipped ? g_windowButtonsCentre : NSHeight(titlebarView.bounds) - g_windowButtonsCentre;
        CGFloat centreInWindowX = g_windowButtonsCentre + rightwardNudge + (g_windowButtonsPitch * buttonIndex);
        CGFloat centreX = [titlebarView convertPoint:NSMakePoint(centreInWindowX, 0.0) fromView:nil].x;
        CGFloat backingScale = std::max(nswin.backingScaleFactor, (CGFloat)1.0);
        NSPoint origin = NSMakePoint(std::round((centreX - NSWidth(frame) / 2.0) * backingScale) / backingScale,
                                     std::round((centreFromBottom - NSHeight(frame) / 2.0) * backingScale) / backingScale);
        if (!NSEqualPoints(frame.origin, origin))
        {
            [button setFrameOrigin:origin];
            movedAny = true;
        }
    }
    return movedAny;
}

void SetWindowButtonsCentre(void* window, float centreFromTop)
{
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    if (nswin == nil)
    {
        return;
    }

    bool isFirstCall = (g_windowButtonsCentre <= 0.0f);
    if (isFirstCall)
    {
        NSButton* closeButton = [nswin standardWindowButton:NSWindowCloseButton];
        NSButton* minimiseButton = [nswin standardWindowButton:NSWindowMiniaturizeButton];
        if (closeButton != nil && minimiseButton != nil)
        {
            g_windowButtonsPitch = NSMidX(minimiseButton.frame) - NSMidX(closeButton.frame);
        }
    }
    g_windowButtonsCentre = centreFromTop;
    PlaceWindowButtons(nswin);
    if (!isFirstCall)
    {
        return;
    }

    // Async on the main queue, so the buttons move after AppKit's own layout
    // for the same change rather than before it.
    NSNotificationName relayoutNotifications[] = {
        NSWindowDidResizeNotification, NSWindowDidEndLiveResizeNotification, NSWindowDidExitFullScreenNotification,
        NSWindowDidBecomeKeyNotification, NSWindowDidResignKeyNotification, NSWindowDidChangeScreenNotification,
        NSWindowDidChangeBackingPropertiesNotification};
    NSWindowButton buttonKinds[] = {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
    for (NSWindowButton buttonKind : buttonKinds)
    {
        NSButton* button = [nswin standardWindowButton:buttonKind];
        if (button == nil)
        {
            continue;
        }
        // Moving it back posts the notification again, and that one finds it in place.
        button.postsFrameChangedNotifications = YES;
        [[NSNotificationCenter defaultCenter] addObserverForName:NSViewFrameDidChangeNotification object:button queue:nil
                                                      usingBlock:^(NSNotification* notification)
        {
            NSView* movedButton = (NSView*)notification.object;
            if (movedButton.window != nil)
            {
                PlaceWindowButtons(movedButton.window);
            }
        }];
    }
    for (NSNotificationName notificationName : relayoutNotifications)
    {
        [[NSNotificationCenter defaultCenter] addObserverForName:notificationName object:nswin queue:[NSOperationQueue mainQueue]
                                                      usingBlock:^(NSNotification* notification)
        {
            NSWindow* sender = (NSWindow*)notification.object;
            PlaceWindowButtons(sender);
            dispatch_async(dispatch_get_main_queue(), ^
            {
                PlaceWindowButtons(sender);
            });
        }];
    }
}

bool KeepWindowButtonsPlaced(void* window)
{
    NSWindow* nswin = (NSWindow*)glfwGetCocoaWindow((GLFWwindow*)window);
    if (nswin == nil)
    {
        return false;
    }
    return PlaceWindowButtons(nswin);
}

// The full-size content view InitNativeMacOSWindow gives the window is
// macOS's own title bar taken off, and the editor drags the window itself
// (EditorUI::OperateDrag), so there is nothing to do here.
void UseOwnTitleBar(void* window, CaptionTest isCaption)
{
    (void)window;
    (void)isCaption;
}

bool HasSystemWindowButtons(void* window)
{
    (void)window;
    return true;
}

void MinimizeWindow(void* window)
{
    glfwIconifyWindow((GLFWwindow*)window);
}

void ToggleMaximizeWindow(void* window)
{
    if (IsWindowMaximized(window))
    {
        glfwRestoreWindow((GLFWwindow*)window);
    }
    else
    {
        glfwMaximizeWindow((GLFWwindow*)window);
    }
}

bool IsWindowMaximized(void* window)
{
    return glfwGetWindowAttrib((GLFWwindow*)window, GLFW_MAXIMIZED) == GLFW_TRUE;
}

float WindowTopBorderHeight(void* window)
{
    // The full-size content view's edge is the window's own, on every side.
    (void)window;
    return 0.0f;
}

void CloseWindow(void* window)
{
    glfwSetWindowShouldClose((GLFWwindow*)window, GLFW_TRUE);
}

unsigned int LoadSystemIconGlyph(unsigned int codepoint, int pixelSize, int& outWidth, int& outHeight)
{
    (void)codepoint;
    (void)pixelSize;
    outWidth = 0;
    outHeight = 0;
    return 0;
}

} // namespace BendGUI

// Every other platform's hooks are BendGUINative.cpp's: the build compiles
// this file on macOS only (windows-port.md D7).
#endif
