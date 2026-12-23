#pragma once

#include "SandboxViewportHost.h"

#include <UiWorld/GameViewportUi.h>

namespace rocks {

class Engine;

} // namespace rocks

namespace rocks::ui {

class UiAssetResolver;

} // namespace rocks::ui

namespace sandbox {

namespace screen {

class ScreenHost;

} // namespace screen

// 공중 항모 데모의 게임 viewport다. 그 쿠킹에는 Widget 화면이 없어 SandboxGameHud가 만들지
// 않으므로, 화면 글자(SkyCarrierHud)가 붙을 층만 만든다. 입력은 받지 않는다.
//
// 사용 예:
//   SkyCarrierViewport viewport(allocator, *window);
//   (void)viewport.Show(engine, *screenHost, uiBrushes.Get());
//
// 수명: window, Show에 준 셋은 이 객체보다 오래 산다. 엔진 Shutdown 전에 지운다. 스레드: 게임 lane.
class SkyCarrierViewport final {
public:
    SkyCarrierViewport(rocks::Allocator& allocator, rocks::platform::Window& window) noexcept;
    ~SkyCarrierViewport() noexcept;
    SkyCarrierViewport(const SkyCarrierViewport&) = delete;
    SkyCarrierViewport& operator=(const SkyCarrierViewport&) = delete;

    // 엔진과 화면에 붙인다. resolver는 null이면 그림을 그리지 않는다. 오류: GameViewportUi
    // 서브시스템이 없으면 NotFound, viewport 생성·붙이기 실패.
    rocks::Result<void> Show(rocks::Engine& engine, screen::ScreenHost& screen,
                             rocks::ui::UiAssetResolver* resolver) noexcept;

private:
    SandboxViewportHost host_;
    rocks::GameViewportUi viewport_;
    rocks::GameViewportUiSubsystem* subsystem_ = nullptr;
    screen::ScreenHost* screen_ = nullptr;
};

} // namespace sandbox
