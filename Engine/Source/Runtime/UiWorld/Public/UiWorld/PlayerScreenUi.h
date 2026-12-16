#pragma once

#include <Gameplay/LocalPlayer.h>
#include <UiWorld/InputModeGameAndUi.h>
#include <UiWorld/InputModeGameOnly.h>
#include <UiWorld/InputModeUiOnly.h>

namespace rocks {

class GameViewportUiSubsystem;

// LocalPlayer 하나의 게임 화면 UI 연결이다(UE UGameViewportClient의 플레이어 추가·제거와
// APlayerController::SetInputMode — Docs/Design/UiToolkit 51.5절). 호스트가
// GameInstanceConfig::localPlayerSubsystems에 넣는다(모듈 catalog에 등록하지 않는다 — 51.5절).
//
// 사용 예:
//   auto* screen = localPlayer.GetSubsystem<PlayerScreenUi>();
//   (void)screen->SetInputMode(InputModeGameOnly{});
//   (void)screen->SetInputMode(InputModeUiOnly{.focus = pauseMenu});
//
// 스레드: 엔진 게임 스레드 전용이다.
class ROCKS_UIWORLD_API PlayerScreenUi final : public LocalPlayerSubsystem {
public:
    // 엔진의 GameViewportUiSubsystem에 이 플레이어를 알린다(창이 붙었으면 layer를 더한다). 그
    // Subsystem이 없으면 NotFound와 Error 로그로 실패한다(그러면 CreateLocalPlayer가 실패한다).
    Result<void> Initialize(LocalPlayer& player) noexcept override;
    // 이 플레이어의 Widget을 떼고 표 항목과 layer를 지운다.
    void Deinitialize(LocalPlayer& player) noexcept override;

    // 입력 모드를 바꾼다. viewport 상태는 창 하나의 것이라 마지막 호출이 이긴다(UE ApplyInputMode).
    // focus만 이 플레이어 것이다. 오류: 창이 붙지 않았으면 NotReady, focus Widget을 찾거나 focus를
    // 주지 못하면 그 오류(입력 상태는 이미 바뀌었다).
    Result<void> SetInputMode(const InputModeUiOnly& mode) noexcept;
    Result<void> SetInputMode(const InputModeGameAndUi& mode) noexcept;
    Result<void> SetInputMode(const InputModeGameOnly& mode) noexcept;

    ObjectHandle Player() const noexcept;

private:
    Result<void> FocusWidget(ObjectHandle widget) noexcept;

    GameViewportUiSubsystem* viewports_ = nullptr;
    ObjectHandle player_{};
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlayerScreenUi, ROCKS_UIWORLD_API)
