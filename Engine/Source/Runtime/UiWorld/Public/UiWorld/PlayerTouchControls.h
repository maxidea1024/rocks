#pragma once

#include <Object/AssetId.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/LocalPlayer.h>
#include <UiScreens/VirtualJoystickOutput.h>

namespace rocks {

class AssetLease;
class GameViewportUi;

// LocalPlayer 하나의 화면 터치 조작이다(UE APlayerController의 CreateTouchInterface·
// ActivateTouchInterface·SetVirtualJoystickVisibility — Docs/Design/TouchInput.ko.md 5.3절).
// TouchControlsAsset을 읽어 게임 viewport에 가상 스틱과 버튼을 띄운다. 호스트가
// GameInstanceConfig::localPlayerSubsystems에 PlayerScreenUi 뒤로 넣는다.
//
// 손가락 사건을 받는 첫 LocalPlayer에게만 뜬다. 터치 플랫폼이거나,
// `input.always_show_touch_controls`가 참이거나, 마우스를 터치로 쓰는 중일 때만 보인다. 처음에는
// `input.default_touch_controls`의 에셋을 쓴다. 고른 에셋과 보임은 LocalPlayer와 함께 살아 맵을
// 옮겨도 남는다.
//
// 사용 예(탈것에 타면 다른 조작으로 바꾼다):
//   auto* touch = localPlayer.GetSubsystem<PlayerTouchControls>();
//   touch->Activate(vehicleControls);
//   touch->ActivateDefault();        // 내리면 설정의 에셋으로
//   touch->SetVisible(false);        // 영상이 나오는 동안
//
// 값은 GameInputFilter가 프레임마다 Update로 받아 게임 입력에 더한다. 스레드: 게임 스레드 전용이다.
class ROCKS_UIWORLD_API PlayerTouchControls final : public LocalPlayerSubsystem {
public:
    PlayerTouchControls() noexcept;
    ~PlayerTouchControls() noexcept override;

    // 오류: 엔진에 GameViewportUiSubsystem이 없으면 NotFound(Error 로그), 할당 실패.
    Result<void> Initialize(LocalPlayer& player) noexcept override;
    // 화면에서 떼고 에셋을 놓는다.
    void Deinitialize(LocalPlayer& player) noexcept override;

    // 이 TouchControlsAsset으로 바꾼다. 빈 id는 끈다. 새 에셋을 읽는 동안은 앞 컨트롤이 남고,
    // 준비된 프레임에 바뀌면서 잡고 있던 것을 모두 놓는다. 읽지 못하면 Error를 남기고 앞 컨트롤을
    // 그대로 둔다. 같은 id를 다시 주면 실패한 읽기만 다시 한다.
    void Activate(AssetId controls) noexcept;
    // 설정(`input.default_touch_controls`)의 에셋으로 되돌린다.
    void ActivateDefault() noexcept;

    // 숨기거나 보인다(기본은 보임). 다음 Update에서 듣는다. 숨기면 잡고 있던 것을 놓는다.
    void SetVisible(bool visible) noexcept;
    bool IsVisible() const noexcept;

    // 이번 프레임에 게임으로 보낼 값이다. 보이는 조건과 에셋을 맞추고, UI 프레임이 새로 시작됐으면
    // 시간을 흘린다. 프레임마다 한 번, UI 라우팅 뒤에 부른다(GameInputFilter가 부른다).
    // mouseActsAsTouch는 이 플레이어 입력이 마우스를 터치로 쓰는 중인지다.
    ui::VirtualJoystickOutput Update(GameViewportUi& viewport, bool mouseActsAsTouch) noexcept;
    // 화면에서 떼고 에셋을 놓는다. 고른 에셋과 보임은 남아 다음 Update가 다시 띄운다. 이 플레이어가
    // 터치를 받지 않는 동안 GameInputFilter가 Update 대신 부른다.
    void Withdraw(GameViewportUi& viewport) noexcept;
    // 잡고 있는 손가락을 모두 취소한다(입력 사건을 잃었을 때 — GameInputFilter가 부른다).
    void ReleaseHeld(GameViewportUi& viewport) noexcept;

    // 에셋을 읽는 중인지다.
    bool IsLoading() const noexcept;

private:
    struct State;

    // 지금 원하는 에셋을 정해 앞 요청과 다르면 새로 요청한다.
    void FollowAsset() noexcept;
    // 설정의 에셋을 정한다. 아직 모르거나 찾지 못했으면 거짓이다.
    bool ResolveDefault() noexcept;
    void Request(AssetId asset) noexcept;
    void CancelRequest() noexcept;
    void OnControlsReady(uint64 serial, Result<AssetLease> lease) noexcept;
    Result<void> Adopt(AssetLease&& lease) noexcept;
    // 컨트롤과 lease를 놓는다.
    void DropControls() noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlayerTouchControls, ROCKS_UIWORLD_API)
