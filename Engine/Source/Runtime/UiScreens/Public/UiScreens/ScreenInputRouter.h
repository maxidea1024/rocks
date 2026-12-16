#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <UiScreens/ScreenDeviceState.h>
#include <UiScreens/ScreenInputHost.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiScreens/ScreenContainer.h>

namespace rocks::ui {

struct ScreenActionMapping {
    Guid domain{};
    Guid action{};
    input::Key key = input::Key::None;
    input::GamepadButton button = input::GamepadButton::Count;
    int32 priority = 0;
};

// 플레이어에게 할당된 이벤트만 전달한다. true는 게임 뷰포트가 같은 입력을 다시 처리하지 않는다는
// 뜻이다.
class ROCKS_UISCREENS_API ScreenInputRouter {
public:
    ScreenInputRouter(Allocator& allocator, Application& application,
                      ScreenContainer& screens) noexcept;
    // 장치 상태 구독을 끊는다(상태는 라우터보다 오래 살 수 있다).
    ~ScreenInputRouter() noexcept;
    ScreenInputRouter(const ScreenInputRouter&) = delete;
    ScreenInputRouter& operator=(const ScreenInputRouter&) = delete;
    Result<void> AddMapping(ScreenActionMapping mapping) noexcept;
    Result<void> RemoveMapping(Guid domain, Guid action) noexcept;
    Span<const ScreenActionMapping> Mappings() const noexcept;
    // 사건 하나를 화면에 보낸다(단독 입구 — UiDemo·시험). 화면 동작 mapping, 활성 화면 범위 안 UI
    // 라우팅, focus 없는 navigation 복구, 뒤로 순서다. 참이면 처리했거나 Menu·modal이 막았다(게임에
    // 주지 않는다). 오류: 라우팅 중 다시 부르면 Busy, UI 라우팅 오류.
    Result<bool> Route(const input::InputEvent& event) noexcept;
    // 게임 viewport가 UI 라우팅(Slate 경로) 뒤 처리되지 않은 사건을 보낸다(UE viewport InputKey →
    // HandleRerouteInput → ProcessInput — CommonGameViewportClient.cpp 26–61·122–150행,
    // Docs/Design/ UiToolkit 51.6절 UG2a 6항). Route와 같되 UI 라우팅을 다시 하지 않는다: 설정
    // 적용·장치 관찰·패드 추적, 동작 mapping, focus 없는 navigation 복구, 뒤로, Menu·modal 차단.
    // 참이면 게임에 주지 않는다. 오류는 Route와 같다.
    //
    // 사용 예(GameViewportUi — UI가 처리하지 않은 키):
    //   auto blocked = router->RouteUnhandled(event);
    //   return blocked && blocked.Value() ? InputRoute::ToUi : InputRoute::ToGame;
    Result<bool> RouteUnhandled(const input::InputEvent& event) noexcept;
    // 게임 viewport에서 UI가 처리한 사건을 알린다. 아무 동작도 하지 않고 설정 적용·장치 관찰·패드
    // 상태 추적만 한다(다음 패드 사건의 새 누름 판정과 장치 알림이 UI가 받은 사건도 따르게).
    // 라우팅 중이면 무시한다.
    void NoteHandled(const input::InputEvent& event) noexcept;
    // 장치 상태를 만들어 준다(한 번 — 다시 부르면 같은 상태). 라우터는 그 상태를 구독해, 바깥에서
    // ScreenDeviceState::SetDevice로 정한 장치도 Device()·OnDeviceChanged에 따른다(UE
    // UCommonInputSubsystem의 장치 하나 — Docs/Design/UiToolkit 39.7절).
    Result<SharedPtr<ScreenDeviceState>> ObserveDevice() noexcept;
    // 바깥 장치 상태를 따른다(한 플레이어의 라우터 여럿이 장치 하나를 나눔 — UE LocalPlayer마다
    // UCommonInputSubsystem 하나, Docs/Design/UiToolkit 51.6절 5항). 라우터 장치는 그 상태 값이
    // 되고(다르면 OnDeviceChanged), 이 라우터가 본 입력도 그 상태를 바꾼다. 앞서 따르던 상태의
    // 구독은 끊는다. 오류: 빈 상태 InvalidArgument, 라우팅 중 Busy, 구독 할당 실패.
    Result<void> ShareDevice(SharedPtr<ScreenDeviceState> state) noexcept;
    ScreenInputDevice Device() const noexcept;
    void SetOnDeviceChanged(Delegate<void(ScreenInputDevice)>&& callback) noexcept;
    // 활성 화면의 입력 설정을 적용할 호스트다(Docs/Design/UiToolkit 21.3절). host는 라우터보다 오래
    // 살아야 한다. nullptr이면 적용하지 않는다. applied는 그 호스트에 이미 적용된 설정이다(다른
    // 라우터가 적용한 것 — 활성 라우터를 바꿀 때 넘기면 같은 모드의 키 풀기·패드 키 취소와 같은
    // 무시를 다시 하지 않는다, UE 라우터 하나와 같다 — 51.6절 5항). 없으면 다음 적용이 처음부터
    // 한다.
    void SetInputHost(ScreenInputHost* host,
                      const Optional<ScreenInputConfig>& applied = {}) noexcept;
    // 활성 화면의 설정이 마지막 적용과 다르면 호스트에 적용한다(UE ApplyUIInputConfig —
    // CommonUIActionRouterBase.cpp 1866행). Route가 맨 앞에서 부르고, 화면을 바꾼 프레임에는
    // 호스트가 입력 전에 한 번 부른다. 적용했으면 true다.
    bool ApplyInputConfig() noexcept;

private:
    void Observe(ScreenInputDevice device) noexcept;
    Result<bool> Dispatch(input::Key key, uint32 pressed) noexcept;
    // routeUi가 거짓이면 UI 라우팅(Slate 경로)을 건너뛴다(RouteUnhandled).
    Result<bool> RouteImpl(const input::InputEvent& event, bool routeUi) noexcept;
    Result<bool> Gamepad(const input::InputEvent& event, bool allowUi, bool routeUi) noexcept;
    // 패드 상태를 기억하고 새로 눌린 단추 묶음을 돌려준다(움직임이 있으면 장치를 Gamepad로 본다).
    // gamepadIndex는 MaxGamepads보다 작아야 한다.
    uint32 TrackGamepad(const input::InputEvent& event) noexcept;
    // 포인터·키 사건으로 장치(터치·키보드 마우스)를 본다.
    void ObservePointerOrKey(const input::InputEvent& event) noexcept;

    Application& app_;
    ScreenContainer& screens_;
    InputAdapter adapter_;
    Array<ScreenActionMapping> mappings_;
    input::GamepadSnapshot pads_[input::MaxGamepads]{};
    SharedPtr<ScreenDeviceState> deviceState_;
    DelegateHandle deviceSubscription_{};
    ScreenInputDevice device_ = ScreenInputDevice::KeyboardMouse;
    Delegate<void(ScreenInputDevice)> deviceChanged_;
    ScreenInputHost* inputHost_ = nullptr;
    // 마지막으로 호스트에 적용한 설정이다(없으면 아직 적용 전).
    Optional<ScreenInputConfig> appliedConfig_;
    bool routing_ = false;
};

} // namespace rocks::ui
