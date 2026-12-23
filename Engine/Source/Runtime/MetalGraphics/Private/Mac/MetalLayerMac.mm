#include "../Apple/MetalLayerHost.h"

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <AppKit/AppKit.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// macOS 창 view(NSView)에 CAMetalLayer를 붙인다(Docs/Design/MacPlatform.ko.md MD7).
namespace rocks::graphics::metal {

CAMetalLayer* AcquireViewLayer(NSObject* view) noexcept {
    CAMetalLayer* layer = [[CAMetalLayer alloc] init];
    if (layer == nil) {
        return nil;
    }

    // layer를 먼저 주고 wantsLayer를 켜면 layer-hosting view가 된다(AppKit이 layer를 바꾸지
    // 않는다).
    NSView* host = static_cast<NSView*>(view);
    [host setLayer:layer];
    [host setWantsLayer:YES];
    return layer;
}

CGFloat ViewContentsScale(NSObject* view) noexcept {
    NSWindow* window = [static_cast<NSView*>(view) window];
    return window != nil ? [window backingScaleFactor] : 1.0;
}

void ConfigurePlatformLayer(CAMetalLayer* layer, bool vsync) noexcept {
    [layer setDisplaySyncEnabled:vsync ? YES : NO];
}

bool QueryViewHdr(NSObject* view, bool& hdr) noexcept {
    NSScreen* screen = [[static_cast<NSView*>(view) window] screen];
    if (screen == nil) {
        return false;
    }

    hdr = [screen maximumPotentialExtendedDynamicRangeColorComponentValue] > 1.0;
    return true;
}

} // namespace rocks::graphics::metal
