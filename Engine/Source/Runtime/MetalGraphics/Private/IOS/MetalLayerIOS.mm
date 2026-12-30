#include "../Apple/MetalLayerHost.h"

// AssertMacros.h의 소문자 매크로(check·verify·require)를 만들지 않게 한다(UE와 같다).
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 0
#include <UIKit/UIKit.h>
#undef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES

// iOS 창 view(UIView)의 CAMetalLayer를 쓴다(Docs/Design/IosPlatform.ko.md 7.1절). PlatformWindow의
// view는 layerClass가 CAMetalLayer라 layer를 새로 붙이지 않는다.
namespace rocks::graphics::metal {

CAMetalLayer* AcquireViewLayer(NSObject* view) noexcept {
    CALayer* layer = [static_cast<UIView*>(view) layer];
    if (![layer isKindOfClass:[CAMetalLayer class]]) {
        return nil;
    }

    return static_cast<CAMetalLayer*>([layer retain]);
}

CGFloat ViewContentsScale(NSObject* view) noexcept {
    return [static_cast<UIView*>(view) contentScaleFactor];
}

void ConfigurePlatformLayer(CAMetalLayer* layer, bool vsync) noexcept {
    (void)layer;
    (void)vsync;
}

bool QueryViewHdr(NSObject* view, bool& hdr) noexcept {
    UIScreen* screen = [[static_cast<UIView*>(view) window] screen];
    if (screen == nil) {
        return false;
    }

    hdr = false;
    if (@available(iOS 16.0, *)) {
        hdr = [screen potentialEDRHeadroom] > 1.0;
    }

    return true;
}

} // namespace rocks::graphics::metal
