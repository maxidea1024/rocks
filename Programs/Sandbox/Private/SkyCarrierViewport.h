#pragma once

#include "SandboxViewportHost.h"
#include "SkyCarrierGraphics.h"
#include "SkyCarrierGraphicsCheck.h"
#include "SkyCarrierGraphicsMenu.h"
#include "SkyCarrierGraphicsOptions.h"
#include "SkyCarrierStartScreen.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Input/InputEvent.h>
#include <Object/AssetId.h>
#include <UiWorld/GameViewportUi.h>

namespace rocks {

class Engine;
class GameInstanceClient;

} // namespace rocks

namespace rocks::ui {

class UiAssetResolver;

} // namespace rocks::ui

namespace sandbox {

namespace screen {

class ScreenHost;

} // namespace screen

// 공중 항모 데모의 게임 viewport다. 그 쿠킹에는 Widget 화면이 없어 SandboxGameHud가 만들지
// 않으므로, 화면 글자(SkyCarrierHud), 그래픽스 옵션창, 시작 화면이 붙을 층을 만든다.
//
// 사용 예:
//   SkyCarrierViewport viewport(allocator, *window);
//   (void)viewport.Show(engine, *screenHost, uiBrushes.Get());
//   (void)viewport.AddGraphics(engine, client, true);
//   ... 프레임마다 HandleKeys → 입력 거르기, 화면 제출 앞에 Update ...
//
// 수명: window, Show·AddGraphics에 준 것은 이 객체보다 오래 산다. 엔진 Shutdown 전에 지운다.
// 스레드: 게임 lane.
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

    // 톱니 단추와 옵션창을 더한다. Show 뒤에 부른다. remember가 참이면 저장한 값을 읽어 적용하고
    // SaveGraphics가 저장한다. 오류: 글자 그림이 없으면 NotFound, 요소 생성 실패.
    rocks::Result<void> AddGraphics(rocks::Engine& engine, rocks::GameInstanceClient& client,
                                    bool remember,
                                    const SkyCarrierGraphicsStart& start = {}) noexcept;
    // 시작 화면을 더한다. Show 뒤에 부른다. 시작을 누르면 기다리던 투어를 시작한다. 오류: 글자
    // 그림이 없으면 NotFound, 요소 생성 실패.
    rocks::Result<void> AddStart(rocks::GameInstanceClient& client) noexcept;
    // choice(`<옵션>=<값>` — 옵션창에 보이는 이름)를 적용한다. 오류: AddGraphics 전이면 NotReady,
    // 그런 이름이 없으면 NotFound(Error 로그).
    rocks::Result<void> ChooseGraphics(rocks::StringView choice) noexcept;
    // 옵션창을 연다.
    void OpenGraphics(SkyCarrierGraphicsTab tab) noexcept;
    // 옵션 표의 자체 시험을 시작한다. Update가 돌린다. 오류: AddGraphics 전이면 NotReady.
    rocks::Result<void> StartGraphicsCheck() noexcept;

    // 자체 시험이다. 시작하지 않았으면 null이다.
    const SkyCarrierGraphicsCheck* GraphicsCheck() const noexcept {
        return check_.Get();
    }

    // 고른 값을 저장한다. 실행이 정상으로 끝날 때 부른다.
    void SaveGraphics() const noexcept;

    rocks::GameViewportUi& Viewport() noexcept {
        return viewport_;
    }

    // 옵션 값이다. AddGraphics 전에는 null이다.
    SkyCarrierGraphics* Graphics() noexcept {
        return graphics_.Get();
    }

    // F10은 옵션창을 여닫고 Esc는 닫는다. 시작 화면에서는 Enter와 Space가 시작이다. 입력을 거르기
    // 전에 부른다.
    void HandleKeys(rocks::Span<const rocks::input::InputEvent> events) noexcept;
    // 옵션창과 시작 화면의 일을 처리한다. 프레임마다 화면을 제출하기 전에 부른다.
    void Update() noexcept;

private:
    // 글자 그림이다. 오류: 그림이 없으면 NotFound.
    rocks::Result<rocks::AssetId> FindLetters(rocks::GameInstanceClient& client) noexcept;
    // 투어를 시작하고 시작 화면을 치운다.
    void StartTour() noexcept;
    // 마우스를 한동안 움직이지 않으면 커서와 톱니를 치운다: 녹화에 남지 않는다.
    void UpdateIdle() noexcept;
    // 옵션창이 열려 있으면 입력은 창만 받고, 닫혀 있으면 단추와 게임이 함께 받는다.
    void ApplyInputMode() noexcept;

    rocks::Allocator& allocator_;
    rocks::platform::Window& window_;
    SandboxViewportHost host_;
    rocks::GameViewportUi viewport_;
    rocks::GameViewportUiSubsystem* subsystem_ = nullptr;
    screen::ScreenHost* screen_ = nullptr;
    rocks::GameInstanceClient* client_ = nullptr;
    rocks::UniquePtr<SkyCarrierGraphics> graphics_;
    rocks::UniquePtr<SkyCarrierGraphicsMenu> menu_;
    rocks::UniquePtr<SkyCarrierGraphicsCheck> check_;
    rocks::UniquePtr<SkyCarrierStartScreen> start_;
    bool remember_ = false;
    // 마우스를 마지막으로 움직인 시각이다.
    rocks::uint64 movedAt_ = 0;
    bool idle_ = false;
    // 입력 모드를 마지막으로 맞춘 상태다.
    bool modeSet_ = false;
    bool modeOpen_ = false;
    bool modeIdle_ = false;
};

} // namespace sandbox
