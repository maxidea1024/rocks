#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Input/InputEvent.h>
#include <Input/InputTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameInstanceClient;
class GameViewportUi;
class PlayerScreenUi;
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
// 사용 예(Sandbox — 창 펌프·패드 폴링·시험 주입 뒤, InputState::BeginFrame 전):
//   toGame.Clear();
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

    // events를 거르고 게임에 줄 사건을 toGame 끝에 붙인다(toGame은 비우지 않는다). 패드 상태
    // 사건은 UI가 주인인 단추를 가리고, UI로 간 패드 사건은 게임이 주인인 눌린 단추만 남긴 같은
    // 패드 상태(축 0)로 바꿔 준다. 오류: 라우팅 전에 toGame에 events 수만큼 자리를 잡지 못하면
    // 그 오류(아무것도 라우팅하지 않는다), GameInstance를 빌리지 못하면 그 오류(그 뒤 사건은
    // 라우팅하지 않는다). 한 사건의 UI 라우팅 오류는 Warning을 남기고 그 사건을 게임에 준다.
    Result<void> Filter(GameInstanceClient& client, GameViewportUi& viewport,
                        Span<const input::InputEvent> events,
                        Array<input::InputEvent>& toGame) noexcept;

    // Filter의 두 단계다. 이벤트가 온 자리에서 바로 답해야 하는 호스트(에디터 패널)는 이벤트마다
    // Route를 부르고, 게임 프레임마다 한 번 InputState::BeginFrame 전에 SyncPlayers를 부른다.
    // SyncPlayers를 더 자주 부르면 다음 프레임으로 미룬 일(FlushPressedKeys)이 앞당겨진다. 인자와
    // 오류는 Filter와 같다. SyncPlayers는 GameInstance를 빌리지 못하면 그 오류다.
    //
    // 사용 예(Strata Tryout):
    //   filter.Route(client, viewport, Span<const input::InputEvent>(&event, 1), toGame); // 이벤트
    //   filter.SyncPlayers(client);                                                       // 프레임
    Result<void> Route(GameInstanceClient& client, GameViewportUi& viewport,
                       Span<const input::InputEvent> events,
                       Array<input::InputEvent>& toGame) noexcept;
    Result<void> SyncPlayers(GameInstanceClient& client) noexcept;

    // 누름 주인 기록을 모두 비운다(호스트가 입력 원천을 갈아 끼울 때).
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
        ObjectHandle controller;
        int32 controllerId = 0;
    };

    // GameInstance 빌림 한 번으로 모은 플레이어(앞에서 MaxPlayers개)와 지금 World다.
    struct Players {
        Player items[MaxPlayers];
        uint32 count = 0;
        World* world = nullptr;
    };

    // 플레이어와 World를 모은다. 넘는 플레이어는 Warning 한 번이다.
    Result<void> Gather(GameInstanceClient& client, Players& players) noexcept;

    // 누름 하나의 주인을 정하고 게임에 줄지 돌려준다. press면 주인이 없을 때 새 주인을 기록하고,
    // release면 주인을 지운다.
    static bool FollowOwner(PressOwner& owner, bool press, bool release, bool toUi) noexcept;
    // 사건 하나의 게임 몫을 정한다(forwarded를 바꿀 수 있다). 거짓이면 게임에 주지 않는다.
    bool DecideForGame(const input::InputEvent& event, bool toUi,
                       input::InputEvent& forwarded) noexcept;

    PressOwner keys_[input::KeyCount]{};
    PressOwner mouseButtons_[static_cast<usize>(input::MouseButton::Count)]{};
    PressOwner touches_[input::MaxTouches]{};
    // 패드마다 지금 눌린 단추와 그 주인(UI·게임) 묶음이다.
    uint32 padButtons_[input::MaxGamepads]{};
    uint32 padUi_[input::MaxGamepads]{};
    uint32 padGame_[input::MaxGamepads]{};
    bool warnedPlayers_ = false;
};

} // namespace rocks
