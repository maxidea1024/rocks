#pragma once

#include "SandboxViewportHost.h"

#include <Core/Memory/Allocator.h>
#include <Object/ObjectRefs.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWorld/GameViewportUi.h>

namespace rocks {

class Engine;
class GameInstanceClient;
class GameViewportUiSubsystem;

} // namespace rocks

namespace sandbox::screen {

class ScreenHost;

} // namespace sandbox::screen

namespace sandbox {

using namespace rocks;

// Sandbox HUD 위젯 에셋의 논리 경로다(UiSampleContent SandboxHudPath와 같다 — Sandbox shipping은
// Developer 모듈을 링크하지 않으므로 따로 둔다. 어긋나면 self-test "sandbox HUD"가 쿠킹에 HUD가
// 없다고 실패한다).
inline constexpr StringView SandboxGameHudPath = "/Game/Ui/W_SandboxHud";

// Sandbox 엔진 창의 게임 HUD다(Docs/Design/UiToolkit 51.5절 "Sandbox HUD"). 쿠킹된 WidgetAsset을
// 읽어 UserWidget으로 만들고 첫 LocalPlayer 화면 layer에 붙인 뒤, 창 화면(ScreenHost)이 상태 패널
// 아래에 그리게 한다. 띄우면 첫 플레이어 입력 모드를 InputModeGameAndUi{}로 건다(첫 클릭이 커서를
// 가두지 않게 — 51.6절 "UG2b 세부"). 입력은 호스트가 Viewport()로 GameInputFilter에 넘긴다.
//
// 사용 예(RunEngine — 화면 시작 뒤, 엔진 Run 전·Shutdown 전):
//   auto hud = UniquePtr<SandboxGameHud>::TryMake(allocator, allocator, *window);
//   auto shown = hud.Value()->Show(engine, client, *screenHost, options.hud);
//   ... engine.Run() ...
//   hud.Value()->Hide();
//   hud.Reset();          // 엔진 Shutdown 전 — 붙었던 Widget의 Registry가 살아 있을 때
//
// 수명: window·engine·screen은 이 객체보다 오래 산다. 엔진 Shutdown 전에 Hide하고 지운다.
// HUD는 Show 때의 World에 묶인다(자동 제거) — World를 바꾸면 HUD가 떨어지고 다시 붙지 않는다
// (Show는 한 번뿐). 지금 Sandbox에는 실행 중 World 교체가 없다. 레벨 전환 때 다시 띄우는 일은
// UG2 이후 게임 흐름 단계 몫이다(Docs/Design/UiToolkit 51.5절 "수명").
// 스레드: 게임 lane(창 스레드)이다.
class SandboxGameHud {
public:
    SandboxGameHud(Allocator& allocator, platform::Window& window) noexcept;
    // 붙어 있으면 Hide한다.
    ~SandboxGameHud() noexcept;
    SandboxGameHud(const SandboxGameHud&) = delete;
    SandboxGameHud& operator=(const SandboxGameHud&) = delete;

    // HUD를 띄운다. 성공이면 true(띄움), false(띄울 것이 없음 — required가 아니고 /Game 쿠킹이나
    // 매니페스트의 HUD 경로가 없음, Info 한 줄)다. 오류(Error 로그와 함께): 엔진에
    // GameViewportUiSubsystem이 없음 NotFound, required인데 쿠킹·HUD 경로가 없음 NotFound, 첫
    // LocalPlayer가 없음 NotFound, 로드·Compile·Instantiate·viewport 만들기·Attach·붙이기의 오류.
    // 두 번 부르면 Busy다. 실패하면 붙인 것을 되돌린다.
    Result<bool> Show(Engine& engine, GameInstanceClient& client, screen::ScreenHost& screen,
                      bool required) noexcept;

    // 화면에서 떼고 Subsystem에서 Detach한 뒤 UserWidget 루트를 놓는다. 띄우지 않았으면 아무
    // 것도 하지 않는다.
    void Hide() noexcept;

    // 띄운 동안의 게임 viewport UI다(입력 거르기 — GameInputFilter). 띄우지 않았으면 null이다.
    GameViewportUi* Viewport() noexcept;

    // 첫 플레이어 입력 모드를 UiOnly(참)나 GameOnly(거짓)로 건다(시험 인자
    // `--hud-ui-only-until-frame`). 오류: 띄우지 않았음 NotReady, 플레이어가 없음 NotFound,
    // SetInputMode의 오류.
    Result<void> SetUiOnlyInput(bool uiOnly) noexcept;

private:
    // 첫 플레이어 PlayerScreenUi에 fn을 부른다(GameInstance 빌림 안).
    template <class Fn>
    Result<void> WithPlayerScreens(Fn&& fn) noexcept;

    Allocator& allocator_;
    SandboxViewportHost host_;
    GameViewportUi viewport_;
    screen::ScreenHost* screen_ = nullptr;
    GameViewportUiSubsystem* subsystem_ = nullptr;
    GameInstanceClient* client_ = nullptr;
    ObjectHandle player_{};
    RootRef<ui::UserWidget> hud_;
};

} // namespace sandbox
