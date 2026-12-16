#pragma once

#include <Core/Result.h>

namespace rocks {

// GameViewportUi가 쓰는 게임 창 기능이다(UE FSceneViewport가 Slate에 요청하는 창 동작 —
// Docs/Design/UiToolkit 51.5절). 호스트(Sandbox·Strata Tryout)가 자기 platform::Window로 구현한다.
// capture는 창 기능이 아니라 GameViewportUi의 논리 상태다(포인터를 UI hit test 없이 게임에 준다).
//
// 사용 예:
//   class WindowViewportHost final : public GameViewportHost {
//   public:
//       explicit WindowViewportHost(platform::Window& window) noexcept : window_(window) {}
//       Result<void> SetCursorVisible(bool visible) noexcept override {
//           return window_.SetCursorVisible(visible);
//       }
//       ...
//   };
//
// 스레드: 게임 lane(GameViewportUi와 같은 스레드)에서 불린다.
class GameViewportHost {
public:
    virtual ~GameViewportHost() noexcept = default;

    // 창 client 위 커서를 보이거나 숨긴다(Window::SetCursorVisible).
    virtual Result<void> SetCursorVisible(bool visible) noexcept = 0;
    // 커서를 viewport 사각형 안에 가둔다(UE LockMouseToWidget(viewport Widget)). 게임 창이면
    // Window::SetMouseLocked, 창 안 viewport면 Window::SetMouseLockArea(패널 사각형) 뒤
    // SetMouseLocked다(51.5절 "창 안 viewport").
    virtual Result<void> SetMouseLocked(bool locked) noexcept = 0;
    // 커서를 client (x, y)에 붙이고 상대 이동을 보낸다(Window::LockPointer — UE high precision).
    virtual Result<void> LockPointer(float x, float y) noexcept = 0;
    // LockPointer를 푼다(Window::UnlockPointer).
    virtual void UnlockPointer() noexcept = 0;

protected:
    GameViewportHost() noexcept = default;
    GameViewportHost(const GameViewportHost&) noexcept = default;
    GameViewportHost& operator=(const GameViewportHost&) noexcept = default;
};

} // namespace rocks
