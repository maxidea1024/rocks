#pragma once

#include <PlatformWindow/Window.h>
#include <UiWorld/GameViewportHost.h>

namespace sandbox {

using namespace rocks;

// Sandbox 엔진 창의 게임 viewport 창 기능이다(Docs/Design/UiToolkit 51.5절 "Sandbox HUD"). 창
// 전체가 viewport라 platform::Window 넷을 그대로 부른다(좌표 변환·영역 잠금 없음).
//
// 사용 예:
//   SandboxViewportHost host(*window);
//   GameViewportUi viewport(allocator, host);
//
// 수명: window는 이 객체보다 오래 산다. 스레드: 게임 lane(창 스레드)이다.
class SandboxViewportHost final : public GameViewportHost {
public:
    explicit SandboxViewportHost(platform::Window& window) noexcept;

    Result<void> SetCursorVisible(bool visible) noexcept override;
    Result<void> SetMouseLocked(bool locked) noexcept override;
    Result<void> LockPointer(float x, float y) noexcept override;
    void UnlockPointer() noexcept override;

private:
    platform::Window& window_;
};

} // namespace sandbox
