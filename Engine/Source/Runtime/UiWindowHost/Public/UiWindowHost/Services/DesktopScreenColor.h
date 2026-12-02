#pragma once

#include <UiCore/ScreenColorService.h>

namespace rocks::ui {

// 화면 색 서비스다(Docs/Design/UiToolkit 25.8절 — 스포이드). OS 커서 아래 화소를 플랫폼 함수로 읽어
// sRGB 바이트를 선형으로 디코딩한다. 창과 상관없는 OS 전체 읽기라 창 연결이 없다. 화면 화소를 읽을
// 수 없는 플랫폼에서는 창 호스트가 달지 않는다(platform::CanReadScreenPixels).
//
// 사용 예:
//   auto screen = SharedPtr<DesktopScreenColor>::TryMake(allocator);
//   (void)app.SetScreenColorService(screen.Value());
class ROCKS_UIWINDOWHOST_API DesktopScreenColor final : public ScreenColorService {
public:
    Result<ScreenColorSample> ReadUnderCursor() noexcept override;
};

} // namespace rocks::ui
