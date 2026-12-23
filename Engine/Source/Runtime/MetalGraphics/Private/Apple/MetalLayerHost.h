#pragma once

#include "MetalCommon.h"

// 창 view와 CAMetalLayer를 잇는 플랫폼 부분이다(Docs/Design/IosPlatform.ko.md 7.1절). macOS는
// Private/Mac(NSView), iOS는 Private/IOS(UIView)가 정의한다. 모두 메인 스레드에서 부른다.
namespace rocks::graphics::metal {

// 창 view(Window::NativeHandle().window — NSView*·UIView*)의 CAMetalLayer를 +1 참조로 돌려준다.
// macOS는 새 layer를 만들어 view에 붙이고(layer-hosting view), iOS는 view의 layer(layerClass가
// CAMetalLayer)를 쓴다. 실패하면 nil이다.
CAMetalLayer* AcquireViewLayer(NSObject* view) noexcept;

// view가 놓인 화면의 배율(점 → pixel)이다.
CGFloat ViewContentsScale(NSObject* view) noexcept;

// 플랫폼에만 있는 layer 설정이다(macOS displaySyncEnabled — iOS는 present가 늘 수직 동기다).
void ConfigurePlatformLayer(CAMetalLayer* layer, bool vsync) noexcept;

// view가 놓인 화면이 SDR 흰색보다 밝은 값(EDR)을 낼 수 있는지를 hdr에 담는다. view가 화면에
// 없으면 거짓을 돌려주고 hdr은 그대로다.
bool QueryViewHdr(NSObject* view, bool& hdr) noexcept;

} // namespace rocks::graphics::metal
