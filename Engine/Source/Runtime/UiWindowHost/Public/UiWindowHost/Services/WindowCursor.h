#pragma once

#include <PlatformWindow/Window.h>
#include <UiCore/CursorService.h>

namespace rocks::ui {

// 창 하나의 커서 서비스다(Docs/Design/UiToolkit 23.5절). UI 창 좌표 = client 픽셀이라 그대로
// 넘긴다. 창 호스트가 Application::SetCursorService로 등록하고, 창을 부수기 전에 Detach한다(잠근
// capture가 서비스를 더 오래 쥘 수 있다).
//
// 사용 예:
//   auto cursor = SharedPtr<WindowCursor>::TryMake(allocator, *window);
//   (void)app.SetCursorService(cursor.Value());
//   ...
//   cursor.Value()->Detach();   // 창을 부수기 전
class ROCKS_UIWINDOWHOST_API WindowCursor final : public CursorService {
public:
    explicit WindowCursor(platform::Window& window) noexcept;
    ~WindowCursor() noexcept override;

    // 잠금과 가두기를 풀고 커서를 보인 뒤 창과의 연결을 끊는다. 그 뒤 UnlockPointer는 아무것도
    // 하지 않고 나머지는 NotReady다.
    void Detach() noexcept;

    Result<void> LockPointer(Vec2 at) noexcept override;
    void UnlockPointer(Vec2 releaseAt) noexcept override;
    Result<void> SetCursorVisible(bool visible) noexcept override;
    Result<void> ConfinePointer(const Optional<IntRect>& area) noexcept override;
    Result<void> MovePointer(Vec2 at) noexcept override;
    // 창과의 연결을 끊었으면 거짓이다.
    bool IsWindowActive() const noexcept override;

private:
    platform::Window* window_;
    // 되돌릴 것이 있는지다(Detach).
    bool hidden_ = false;
    bool confined_ = false;
};

} // namespace rocks::ui
