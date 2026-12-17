#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Gameplay/LocalPlayer.h>
#include <UiScreens/ScreenDeviceState.h>
#include <UiScreens/ScreenInputHost.h>
#include <UiWorld/InputModeGameAndUi.h>
#include <UiWorld/InputModeGameOnly.h>
#include <UiWorld/InputModeUiOnly.h>
#include <UiWorld/InputRoute.h>
#include <UiWorld/PlayerScreenInfo.h>

namespace rocks {

namespace input {
struct InputEvent;
} // namespace input

namespace ui {
class ScreenInputRouter;
struct ScreenActionMapping;
} // namespace ui

class GameViewportUi;
class GameViewportUiSubsystem;
class PlayerController;

// LocalPlayer 하나의 게임 화면 UI 연결이다(UE UGameViewportClient의 플레이어 추가·제거,
// APlayerController::SetInputMode·SetShowMouseCursor, CommonUI 플레이어별 동작 라우터 —
// Docs/Design/ UiToolkit 51.5·51.6절). 호스트가 GameInstanceConfig::localPlayerSubsystems에
// 넣는다(모듈 catalog에 등록하지 않는다 — 51.5절).
//
// 화면 입력: AddScreens로 등록한 화면 컨테이너마다 ScreenInputRouter를 든다. 활성 화면이 있는
// 컨테이너 중 layer가 가장 큰 것(같으면 나중에 더한 것)의 라우터가 활성이고, viewport 라우팅(UI
// 먼저, 처리하지 않은 입력은 라우터)과 화면 입력 설정 적용을 맡는다. 활성 화면이 있는 컨테이너가
// 없으면 마지막 라우터가 라우팅만 하고(빈 컨테이너는 Game 모드라 차단이 풀린다) 설정은 마지막 적용
// 그대로다.
//
// 호스트 순서(프레임마다): 사건마다 World 빌림 없이 RouteInput → 플레이어마다 그 PC의 World 빌림
// 안에서 Sync. 라우팅 중 PC 쪽 적용(이동·시선 무시·Flush)은 의도만 적고 Sync가 적용한다(51.6절
// 7항).
//
// 사용 예:
//   auto* screen = localPlayer.GetSubsystem<PlayerScreenUi>();
//   (void)screen->AddScreens(menuStack, 1);
//   auto route = screen->RouteInput(event);              // 빌림 없이
//   screen->Sync(localPlayer.PlayerControllerHandle(), pc); // PC의 World 빌림 안에서
//   (void)screen->SetInputMode(InputModeGameOnly{});
//
// 스레드: 엔진 게임 스레드 전용이다.
class ROCKS_UIWORLD_API PlayerScreenUi final : public LocalPlayerSubsystem,
                                               public ui::ScreenInputHost {
public:
    PlayerScreenUi() noexcept;
    ~PlayerScreenUi() noexcept override;

    // 엔진의 GameViewportUiSubsystem에 이 플레이어를 알린다(창이 붙었으면 layer를 더한다). 그
    // Subsystem이 없으면 NotFound와 Error 로그로 실패한다(그러면 CreateLocalPlayer가 실패한다).
    Result<void> Initialize(LocalPlayer& player) noexcept override;
    // 라우터를 모두 지우고 이 플레이어의 Widget을 떼고 표 항목과 layer를 지운다. RouteInput 안(UI
    // 처리기가 이 플레이어를 지움)이면 라우터의 입력 호스트만 떼고, 라우터는 돌아온 RouteInput이
    // 놓을 때 지운다(UE는 LocalPlayer가 GC까지 산다 — 51.6절 "UG2b 세부" 빌림 순서 2).
    void Deinitialize(LocalPlayer& player) noexcept override;

    // 입력 모드를 바꾼다. viewport 상태는 창 하나의 것이라 마지막 호출이 이긴다(UE ApplyInputMode).
    // focus만 이 플레이어 것이다. 오류: 창이 붙지 않았으면 NotReady, focus Widget을 찾거나 focus를
    // 주지 못하면 그 오류(입력 상태는 이미 바뀌었다).
    Result<void> SetInputMode(const InputModeUiOnly& mode) noexcept;
    Result<void> SetInputMode(const InputModeGameAndUi& mode) noexcept;
    // viewport에 키보드 focus를 요청하고 바로 capture한다(상대 이동).
    Result<void> SetInputMode(const InputModeGameOnly& mode) noexcept;

    // 화면 컨테이너 Widget(ScreenStackWidget·ScreenQueueWidget 등)을 이 플레이어 화면 입력에
    // 등록한다(51.6절 5항). container는 이 플레이어 layer나 전체 화면 canvas에 붙일(또는 붙은)
    // Widget이고, 이 호출이 그 컨테이너를 이 플레이어 UI 사용자에 묶는다(BindPlayer — Element를
    // 만들기 전에 불러야 한다). layer가 클수록 위다. 라우터는 컨테이너 Element가 생긴 뒤 첫 고르기
    // (RouteInput·Sync)에서 만든다. 창을 떼었다 다시 붙이면 등록이 모두 지워지므로 다시 부른다.
    // 오류: 창이 붙지 않았으면 NotReady, handle이 비었거나 화면 컨테이너 Widget이 아니면
    // InvalidArgument, 이미 등록했으면 AlreadyExists, 다른 사용자로 이미 Element를 만들었으면 Busy.
    Result<void> AddScreens(ObjectHandle container, int32 layer) noexcept;
    // 등록을 지우고 그 라우터를 지운다. 오류: 등록이 없으면 NotFound, RouteInput 안(UI 처리기)에서
    // 부르면 Busy(라우팅 중인 라우터를 지울 수 없다).
    Result<void> RemoveScreens(ObjectHandle container) noexcept;

    // 화면 동작을 이 플레이어의 모든 화면 라우터(지금 있는 것과 나중에 만드는 것)에 더한다(51.6절
    // "UG2c 세부"). 키는 Sync가 복사한 그 PC 평가기의 바인딩이다(리바인딩을 따른다). 오류:
    // Initialize 전 NotReady, RouteInput 안(UI 처리기)이면 Busy, 그 밖은
    // ScreenInputRouter::AddMapping과 같다. 실패하면 아무 라우터에도 남지 않는다.
    //
    // 사용 예:
    //   (void)screens->AddActionMapping({menuDomain, confirmAction, 0});
    Result<void> AddActionMapping(ui::ScreenActionMapping mapping) noexcept;
    // 오류: Initialize 전 NotReady, RouteInput 안이면 Busy, 없으면 NotFound.
    Result<void> RemoveActionMapping(Guid domain, Guid action) noexcept;

    // 이 플레이어의 입력 사건 하나를 보낸다. 활성 라우터를 고른 뒤 GameViewportUi::RouteInput이다
    // (UI 먼저, 처리하지 않은 입력은 라우터 — 메뉴·modal이면 ToUi). World 빌림 밖에서 부른다(UI
    // 처리기가 엔진·GameInstance 빌림을 쓸 수 있다). 오류: 창이 붙지 않았으면 NotReady, 라우팅
    // 오류.
    Result<InputRoute> RouteInput(const input::InputEvent& event) noexcept;
    // 라우팅이 적은 PC 쪽 의도를 그 PC에 적용한다(51.6절 7항). 프레임마다 라우팅 뒤 부른다(사건이
    // 없어도). controllerHandle은 LocalPlayer::PlayerControllerHandle()이고 controller는 그 World
    // 빌림 안에서 푼 PC다(없으면 null). 하는 일: PC가 바뀌면 무시 적용 값을 비우고 PC 커서를 마지막
    // 설정에서 다시 정함, PC 있음과 커서를 viewport에 알림, 활성 라우터 고르기와 설정 적용, 이동·
    // 시선 무시 맞춤, 앞 프레임에 요청한 Flush(PC가 없으면 버림), 컨테이너마다 활성 화면의 mapping
    // context(Screen::InputMapping)를 PC 에셋 컨텍스트로 맞춤(51.6절 "UG2c 세부" — 상주가 아니면
    // Warning 한 번·다음 Sync 재시도). RouteInput 안(UI 처리기)에서
    // 부르면 Warning을 남기고 아무것도 하지 않는다(라우팅 중인 라우터를 지울 수 있다).
    void Sync(ObjectHandle controllerHandle, PlayerController* controller) noexcept;

    // 이 플레이어 PC의 커서 표시다(UE APlayerController::SetShowMouseCursor, 기본 거짓). viewport는
    // PC가 있는 첫 플레이어의 값을 쓴다(커서 보임·capture의 상대 이동·놓음 때 capture 해제 — 51.6절
    // 3항). 화면 설정 적용도 이 값을 바꾼다. 값은 Sync가 마지막으로 본 PC의 것이고, PC를 보기 전에
    // 정한 값은 처음 보는 PC의 것이다(UE는 BeginPlay에서 켠 값이 그 PC에 남는다). Sync가 PC 교체를
    // 보면 마지막 화면 설정에서 다시 정한다(설정이 없으면 거짓).
    void SetShowMouseCursor(bool show) noexcept;
    bool ShowMouseCursor() const noexcept;

    // 이 플레이어의 입력 장치 상태다(라우터들이 나누는 것 — 장치·패드 이름·지원 장치, 51.7절 UG3a
    // 3항). 설정(InputIconSettings)의 기본 장치·지원 장치·기본 패드 이름으로 시작하고, 설정을 다시
    // 읽으면 다음 Sync가 지원 장치를 다시 넣는다. Initialize 전 null이다.
    SharedPtr<ui::ScreenDeviceState> DeviceState() const noexcept;
    // 패드 종류 이름을 정한다(UE UCommonInputSubsystem::SetGamepadInputType — 같은 이름이어도 장치
    // 상태가 알려 아이콘을 다시 고른다). 오류: Initialize 전 NotReady, 설정 canChangeGamepadType이
    // 거짓이면 Unsupported, 할당 실패.
    Result<void> SetGamepadName(StringView name) noexcept;

    // 이 플레이어의 화면 동작 snapshot이다(장치 상태·바인딩 key·액션 표시 자료·활성 화면 표시
    // 동작과 바뀜 알림 — Docs/Design/UiToolkit 51.7절 "UG3b2 구현 세부"). 동작 아이콘·표시줄 위젯이
    // 쥐고 PC 빌림 없이 읽는다. Sync가 채우고, 바뀐 프레임에 한 번 알린다. 플레이어를 지우면 목록을
    // 비우고 한 번 알린다(쥔 쪽은 계속 읽을 수 있다). Initialize 전 null이다.
    //
    // 사용 예:
    //   SharedPtr<PlayerScreenInfo> info = local.GetSubsystem<PlayerScreenUi>()->Info();
    //   for (const ui::BoundScreenAction& action : info->Actions()) { /* 표시줄 단추 */ }
    SharedPtr<PlayerScreenInfo> Info() const noexcept;

    ObjectHandle Player() const noexcept;
    // 지금 활성 라우터다(없으면 nullptr). 다음 고르기까지 유효하다(시험·진단용).
    ui::ScreenInputRouter* ActiveRouter() const noexcept;

    // ScreenInputHost — 활성 라우터만 부른다.
    void SetIgnoreMoveInput(bool ignore) noexcept override;
    void SetIgnoreLookInput(bool ignore) noexcept override;
    void ApplyViewportInput(const ui::ScreenInputConfig& config,
                            bool touchDevice) noexcept override;
    void FlushPressedKeys() noexcept override;
    // generic이 아닌 화면 동작을 마지막 Sync의 PC handle과 함께 쌓고 참이다. 다음 Sync가 그 PC
    // 평가기에 크기 1 값으로 넣는다(PC가 바뀌었거나 없으면 Debug 뒤 버림 — 51.7절 UG3b 7항,
    // "UG3b3 구현 세부" 5·6항). 자리를 잡지 못하면 Warning 뒤 거짓이다(라우터가 콜백으로 처리한다).
    bool InjectScreenAction(Guid action) noexcept override;

private:
    struct State;

    Result<void> FocusWidget(ObjectHandle widget) noexcept;
    // 붙은 viewport다. 붙임 세대가 바뀌었으면 등록·라우터를 먼저 모두 지운다.
    GameViewportUi* LiveViewport() noexcept;
    // 컨테이너 Element를 따라 라우터를 만들거나 지우고 활성 라우터를 고른다(바뀌면 입력 호스트를
    // 옮기고 viewport에 알린다). 활성이면 설정을 적용한다.
    void SelectRouter(GameViewportUi& viewport) noexcept;
    void DropRouters() noexcept;
    void ReportCursor() noexcept;
    // 활성 화면들의 mapping context로 PC의 에셋 컨텍스트를 맞춘다(Sync — PC의 World 빌림 안).
    void SyncInputContexts(State& state, PlayerController& controller) noexcept;
    // 활성 동작 목록의 지문을 비교해 다르면 다시 모으고 snapshot에 알린다(Sync — 라우터 고르기 뒤,
    // 51.7절 UG3b 4·6항).
    void RefreshActions(State& state) noexcept;
    // 쌓인 주입을 그 PC 평가기에 넣는다(Sync — PC의 World 빌림 안). controller가 null이면 모두
    // 버린다.
    void ApplyInjections(State& state, ObjectHandle controllerHandle,
                         PlayerController* controller) noexcept;

    // RouteInput이 라우팅 동안 사본을 쥔다(처리기가 이 플레이어를 지워도 라우터가 산다).
    SharedPtr<State> state_;
    Engine* engine_ = nullptr;
    GameViewportUiSubsystem* viewports_ = nullptr;
    ObjectHandle player_{};
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlayerScreenUi, ROCKS_UIWORLD_API)
