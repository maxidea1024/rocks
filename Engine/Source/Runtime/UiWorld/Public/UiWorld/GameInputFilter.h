#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Input/InputEvent.h>
#include <Input/InputTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameInstanceClient;
class GameViewportUi;
class PlayerScreenUi;
class PlayerTouchControls;
class World;

// 프레임 입력 사건 중 게임에 줄 것만 남긴다(UE: viewport·라우터가 Handled로 본 입력은
// PlayerController로 보내지 않는다 — Docs/Design/UiToolkit 51.6절 "UG2b 세부"). 사건마다 장치의
// LocalPlayer를 정해 PlayerScreenUi::RouteInput(UI 먼저·메뉴 차단)으로 보내고, 누름의 반복·놓음은
// 그 누름을 받은 쪽(주인)을 따른다. 끝에 플레이어마다 그 PC의 World 빌림 안에서
// PlayerScreenUi::Sync를 부른다(사건이 없는 프레임에도).
//
// UI 처리기는 엔진·GameInstance 빌림을 쓸 수 있다 — UI로 보낸 사건 뒤에는 플레이어와 World를
// 다시 모은다. 처리기는 라우팅 중인 플레이어 자신도 지울 수 있다(그 사건은 UI 몫으로 끝나고 다음
// 사건부터 그 플레이어가 없다).
//
// 장치 → 플레이어: 키보드·마우스·터치·창 사건은 첫 LocalPlayer, 패드 i는 ControllerId가 i인
// LocalPlayer다. 맞는 플레이어·PlayerScreenUi·layer가 없으면 그대로 게임에 준다.
//
// IME 기록 마커는 플레이어를 고르기 전에 지금 글자를 받는 편집 칸에 처리하고 게임에는 주지 않는다.
// 거르기가 실패해 버리는 프레임에서도 처리한다(Docs/Design/UiToolkit 53.18절).
//
// 덮는 입력 층(GameViewportUi::BeginOverlayInput — 콘솔 등)이 열려 있으면 플레이어가 없어도 모든
// 사건이 그 층으로 간다. 층이 열리면 게임이 누르고 있던 키, 마우스 단추, 손가락, 패드의 놓음을 다음
// Route나 SyncPlayers가 게임에 보낸다. 그 뒤에 온 진짜 놓음은 게임에 가지 않는다. 열린 동안
// SyncPlayers가 PlayerController의 입력 액션을 비워, 만든 놓음으로 Released·Tap이 발동하지 않는다
// (Docs/Design/GameConsole.ko.md 4.2절).
//
// 화면 터치 조작: 끝에 플레이어마다 PlayerTouchControls의 값을 받아 그 ControllerId의 가상 패드
// 상태(VirtualGamepad)와 키 사건으로 toGame에 더한다(Docs/Design/TouchInput.ko.md 5.3절). 메뉴가
// 게임 입력을 막는 플레이어의 값은 보내지 않는다. 지난 프레임에 보낸 값을 기억해, 플레이어가
// 지워져도 놓음을 보낸다.
//
// 사용 예(Sandbox — 창 펌프·패드 폴링·시험 주입 뒤, InputState::BeginFrame 전):
//   toGame.Clear();
//   if (queueDropped) {
//       filter.NoteEventsLost();
//   }
//
//   if (filter.Filter(client, viewport, queue.Events(), toGame)) {
//       input.BeginFrame(toGame.View());
//   }
//
// 스레드: 엔진 게임 스레드 전용이다. GameInstance·World 빌림 밖에서 부른다.
class ROCKS_UIWORLD_API GameInputFilter final {
public:
    // 한 프레임에 다루는 LocalPlayer 수의 상한이다(UE 분할 화면 최대 4보다 넉넉하다). 넘는
    // 플레이어는 Warning 한 번이고, 그 입력은 게임에 바로 가며 Sync하지 않는다.
    static constexpr uint32 MaxPlayers = 8;

    GameInputFilter() noexcept = default;

    // events를 거르고 게임에 줄 사건을 toGame 끝에 붙인다(toGame은 비우지 않는다). 실패하면 이
    // 프레임의 사건을 잃은 것이다. 호스트는 toGame을 쓰지 않고 InputState에 유실로 알리며, 다음
    // Filter가 터치 조작을 모두 놓는다. 패드 상태
    // 사건은 UI가 주인인 단추를 가리고, UI로 간 패드 사건은 게임이 주인인 눌린 단추만 남긴 같은
    // 패드 상태(축 0)로 바꿔 준다. 오류: 라우팅 전에 toGame에 보낼 수 있는 만큼 자리를 잡지 못하면
    // 그 오류(아무것도 라우팅하지 않는다), 터치 조작 값의 자리를 잡지 못하면 그 오류,
    // GameInstance를 빌리지 못하면 그 오류(그 뒤 사건은 라우팅하지 않는다). 한 사건의 UI 라우팅
    // 오류는 Warning을 남기고 그 사건을 게임에 준다.
    Result<void> Filter(GameInstanceClient& client, GameViewportUi& viewport,
                        Span<const input::InputEvent> events,
                        Array<input::InputEvent>& toGame) noexcept;

    // Filter의 두 단계다. 이벤트가 온 자리에서 바로 답해야 하는 호스트(에디터 패널)는 이벤트마다
    // Route를 부르고, 게임 프레임마다 한 번 InputState::BeginFrame 전에 SyncPlayers를 부른다.
    // SyncPlayers를 더 자주 부르면 다음 프레임으로 미룬 일(FlushPressedKeys)이 앞당겨진다. 인자와
    // 오류는 Filter와 같다. SyncPlayers는 화면 터치 조작의 값을 toGame 끝에 더한다. 어느 쪽이든
    // 실패하면 호스트는 그 프레임의 toGame을 쓰지 않고 InputState에 유실로 알린다.
    //
    // 사용 예(Strata Tryout):
    //   filter.Route(client, viewport, Span<const input::InputEvent>(&event, 1), toGame); // 이벤트
    //   filter.SyncPlayers(client, viewport, toGame);                                     // 프레임
    Result<void> Route(GameInstanceClient& client, GameViewportUi& viewport,
                       Span<const input::InputEvent> events,
                       Array<input::InputEvent>& toGame) noexcept;
    Result<void> SyncPlayers(GameInstanceClient& client, GameViewportUi& viewport,
                             Array<input::InputEvent>& toGame) noexcept;

    // 이번 프레임에 넘길 사건 가운데 일부를 큐가 버렸다. 그 안에 손을 뗀 사건이 있었을 수 있으므로
    // 다음 Filter(또는 SyncPlayers)가 터치 조작이 잡고 있던 것을 모두 놓는다. InputState에도 유실로
    // 알려야 한다.
    void NoteEventsLost() noexcept;
    // 누름 주인 기록을 모두 비우고 터치 조작을 놓는다(호스트가 입력 소스를 갈아 끼울 때).
    void Reset() noexcept;

private:
    enum class PressOwner : uint8 {
        None,
        Game,
        Ui
    };

    struct Player {
        ObjectHandle handle;
        PlayerScreenUi* screens = nullptr;
        PlayerTouchControls* touchControls = nullptr;
        ObjectHandle controller;
        int32 controllerId = 0;
        // 이 플레이어 입력이 마우스를 터치로 쓰는 중인지다.
        bool mouseActsAsTouch = false;
    };

    // GameInstance 빌림 한 번으로 모은 플레이어(앞에서 MaxPlayers개)와 지금 World다.
    struct Players {
        Player items[MaxPlayers];
        uint32 count = 0;
        World* world = nullptr;
    };

    // 키 집합의 낱말 크기다.
    static constexpr uint32 KeyWordBits = 64;
    static constexpr uint32 KeyWords = (input::KeyCount + KeyWordBits - 1) / KeyWordBits;

    // 터치 조작이 한 프레임에 보내는 값(모든 플레이어를 합친 것)이다.
    struct VirtualInput {
        input::GamepadSnapshot pads[input::MaxGamepads]{};
        // 실제 패드 값을 대신할 축 묶음이다.
        uint32 axes[input::MaxGamepads]{};
        uint64 keys[KeyWords]{};
    };

    // Route의 본체다. 실패 뒤 정리는 Route가 한다.
    Result<void> RouteEvents(GameInstanceClient& client, GameViewportUi& viewport,
                             Span<const input::InputEvent> events,
                             Array<input::InputEvent>& toGame) noexcept;
    // 플레이어마다 PlayerScreenUi::Sync를 부른다.
    Result<void> SyncScreens(GameInstanceClient& client) noexcept;
    // 실패한 프레임을 버린다. 다음 Route가 터치 조작을 놓는다.
    void DropFrame() noexcept;
    // 플레이어마다 터치 조작 값을 받아 바뀐 것을 toGame에 더한다. 오류: GameInstance를 빌리지
    // 못함, 할당 실패(아무것도 더하지 않는다).
    Result<void> SendTouchControls(GameInstanceClient& client, GameViewportUi& viewport,
                                   Array<input::InputEvent>& toGame) noexcept;
    // 덮는 입력 층이 새로 열렸으면 게임이 가진 누름의 놓음을 toGame에 더하고 주인을 UI로 바꾼다.
    // HeldByGame()만큼의 자리를 먼저 잡아 두어야 한다.
    void ReleaseForOverlay(GameViewportUi& viewport, Array<input::InputEvent>& toGame) noexcept;
    // 플레이어마다 그 PC의 입력 액션을 비운다(PlayerActionInput::Flush). 오류: GameInstance를
    // 빌리지 못함.
    Result<void> FlushActionInput(GameInstanceClient& client) noexcept;
    // ReleaseForOverlay가 지금 보낼 수 있는 사건 수의 상한이다.
    usize HeldByGame() const noexcept;
    // 누름 주인 기록을 비운다.
    void ClearOwners() noexcept;
    // 사건을 잃어 믿을 수 없는 주인 기록을 비운다(손가락·마우스 단추·게임이 가진 키).
    void ForgetLostOwners() noexcept;
    static void ReleaseTouchControls(GameViewportUi& viewport, const Players& players) noexcept;
    bool IsVirtualKeyDown(usize key) const noexcept;

    // 플레이어와 World를 모은다. 넘는 플레이어는 Warning 한 번이다.
    Result<void> Gather(GameInstanceClient& client, Players& players) noexcept;

    // 누름 하나의 주인을 정하고 게임에 줄지 돌려준다. press면 주인이 없을 때 새 주인을 기록하고,
    // release면 주인을 지운다.
    static bool FollowOwner(PressOwner& owner, bool press, bool release, bool toUi) noexcept;
    // 사건 하나의 게임 몫을 정한다(forwarded를 바꿀 수 있다). 거짓이면 게임에 주지 않는다.
    bool DecideForGame(const input::InputEvent& event, bool toUi,
                       input::InputEvent& forwarded) noexcept;

    // 덮는 층을 열 때 입력 액션을 비우는 프레임의 수다. 그 프레임에 누른 키는 평가를 거친 다음
    // 프레임에야 비울 수 있다.
    static constexpr uint32 OverlayActionFlushes = 2;

    PressOwner keys_[input::KeyCount]{};
    PressOwner mouseButtons_[static_cast<usize>(input::MouseButton::Count)]{};
    PressOwner touches_[input::MaxTouches]{};
    // 게임에 마지막으로 준 손가락 자리다(놓음을 만들 때 쓴다).
    Vec2 touchPositions_[input::MaxTouches]{};
    // 패드마다 지금 눌린 단추와 그 주인(UI·게임) 묶음이다.
    uint32 padButtons_[input::MaxGamepads]{};
    uint32 padUi_[input::MaxGamepads]{};
    uint32 padGame_[input::MaxGamepads]{};
    // 게임에 마지막으로 준 그 패드의 축 가운데 0이 아닌 것이 있다.
    bool padMoved_[input::MaxGamepads]{};
    // 게임에 마지막으로 보낸 터치 조작 값이다.
    VirtualInput sent_;
    // 이번 프레임의 끝 사건을 잃었다. 라우팅이 끝나면 터치 조작을 놓는다.
    bool eventsLost_ = false;
    // 앞 프레임을 통째로 잃었다. 다음 Route가 라우팅 앞에서 터치 조작을 놓는다.
    bool releaseHeld_ = false;
    // 덮는 층 때문에 놓음을 보낸 뒤 입력 액션을 더 비울 프레임의 수다.
    uint32 actionFlushes_ = 0;
    bool warnedPlayers_ = false;
    bool warnedController_ = false;
};

} // namespace rocks
