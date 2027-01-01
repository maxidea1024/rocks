#include <UiWorld/GameInputFilter.h>

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Input/InputState.h>
#include <Input/TextInputMarker.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/PlayerScreenUi.h>
#include <UiWorld/PlayerTouchControls.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogGameInputFilter{"UiWorld"};

// 창 사건이다. UI가 받아도 게임의 입력 상태를 함께 정리해야 한다.
bool GameInputIsWindowEvent(input::InputEventType type) noexcept {
    return type == input::InputEventType::FocusLost ||
           type == input::InputEventType::PointerCaptureLost ||
           type == input::InputEventType::MouseLeave ||
           type == input::InputEventType::NonClientPressed;
}

// 사건의 장치가 패드면 그 번호, 아니면 음수다.
int32 GameInputPadOf(const input::InputEvent& event) noexcept {
    return event.type == input::InputEventType::GamepadState
               ? static_cast<int32>(event.gamepadIndex)
               : -1;
}

// 거르기가 실패해 호스트가 이 프레임을 버릴 때 아직 알리지 않은 창 사건만은 viewport·UI에
// 알린다(51.6절 개정 29·31 — capture·hover·팝업이 남지 않게). 이미 알린 앞 사건을 다시 알리면 뒤
// 사건(누름)이 건 capture를 풀므로 events는 알리지 않은 나머지다. 할당하지 않는 반복이다. 플레이어
// 표를 믿을 수 없으므로 null 플레이어로 알린다(viewport가 첫 플레이어 layer의 사용자를 쓴다).
// IME 기록도 처리한다. 버리면 확정한 글자가 다음 IME 메시지까지 안 보인다. 가장 나중 번호 하나가 앞
// 기록을 모두 맡는다(53.18절).
void GameInputNoteLostEvents(GameViewportUi& viewport,
                             Span<const input::InputEvent> events) noexcept {
    if (const auto record = input::NewestTextInputRecord(events)) {
        viewport.ProcessTextInput(*record);
    }

    for (const input::InputEvent& event : events) {
        if (auto noted = viewport.NoteWindowEvent(ObjectHandle{}, event); !noted) {
            Log::Warning(LogGameInputFilter,
                         "A window event of a dropped input frame could not be reported to the "
                         "game UI: {Error}",
                         ErrorCodeName(noted.Error()));
        }
    }
}

} // namespace

Result<void> GameInputFilter::Filter(GameInstanceClient& client, GameViewportUi& viewport,
                                     Span<const input::InputEvent> events,
                                     Array<input::InputEvent>& toGame) noexcept {
    if (auto routed = Route(client, viewport, events, toGame); !routed) {
        return routed;
    }

    return SyncPlayers(client, viewport, toGame);
}

Result<void> GameInputFilter::Route(GameInstanceClient& client, GameViewportUi& viewport,
                                    Span<const input::InputEvent> events,
                                    Array<input::InputEvent>& toGame) noexcept {
    auto routed = RouteEvents(client, viewport, events, toGame);
    if (!routed) {
        DropFrame();
    }

    return routed;
}

Result<void> GameInputFilter::SyncPlayers(GameInstanceClient& client, GameViewportUi& viewport,
                                          Array<input::InputEvent>& toGame) noexcept {
    auto synced = SyncScreens(client);
    if (synced) {
        // 마지막 사건이나 게임 코드가 덮는 층을 열었을 수 있다.
        synced = toGame.TryReserve(toGame.Size() + HeldByGame());
    }

    if (synced) {
        ReleaseForOverlay(viewport, toGame);
        // 평가보다 먼저 비워야 만든 놓음이 Released·Tap을 발동하지 않는다. Flush는 마지막 평가에서
        // 눌려 있던 것만 다루므로, 여는 프레임에 누른 키는 그사이 닫았어도 다음 프레임에 비운다.
        if (actionFlushes_ != 0 || viewport.HasOverlayInput()) {
            synced = FlushActionInput(client);
        }
    }

    if (synced) {
        // 화면 터치 조작의 값을 더한다. 라우팅이 손가락을, Sync가 메뉴 상태를 이미 맞췄다.
        synced = SendTouchControls(client, viewport, toGame);
    }

    if (!synced) {
        DropFrame();
    }

    return synced;
}

void GameInputFilter::DropFrame() noexcept {
    // 호스트가 이 프레임을 버린다. 다음 프레임의 사건은 새것이므로 그 앞에서 놓는다.
    ForgetLostOwners();
    releaseHeld_ = true;
    eventsLost_ = false;
}

Result<void> GameInputFilter::RouteEvents(GameInstanceClient& client, GameViewportUi& viewport,
                                          Span<const input::InputEvent> events,
                                          Array<input::InputEvent>& toGame) noexcept {
    // 할당 실패가 UI 부작용 앞에서만 나도록 게임 몫 자리를 먼저 잡는다. 한 사건은 많아야 하나이고,
    // 그 사건의 누름을 덮는 층이 열릴 때 놓는 사건이 하나 더 있을 수 있다.
    if (auto reserved = toGame.TryReserve(toGame.Size() + HeldByGame() + events.Size() * 2);
        !reserved) {
        GameInputNoteLostEvents(viewport, events);
        return reserved;
    }

    // 1. GameInstance 빌림 안에서 플레이어를 모으고 나온다(UI 처리기가 엔진·GameInstance 빌림을
    // 쓸 수 있다 — 51.6절 UG2a 7항).
    Players players;
    if (auto gathered = Gather(client, players); !gathered) {
        GameInputNoteLostEvents(viewport, events);
        return gathered;
    }

    if (releaseHeld_) {
        releaseHeld_ = false;
        ReleaseTouchControls(viewport, players);
    }

    // 2. 사건마다 빌림 없이 UI로 보내고 게임 몫을 정한다. 처리기가 플레이어를 지우거나 World를
    // 바꿀 수 있으므로 UI로 보낸 뒤에는 다시 모은다.
    for (usize eventIndex = 0; eventIndex < events.Size(); ++eventIndex) {
        const input::InputEvent& event = events[eventIndex];
        // 앞 사건의 처리기가 덮는 층을 열었으면 이 사건보다 먼저 놓는다.
        const bool wasCovered = viewport.HasOverlayInput();
        ReleaseForOverlay(viewport, toGame);
        // 미룬 닫기가 여기서 일어나면 그 처리기가 플레이어를 지우거나 World를 바꿀 수 있다.
        if (wasCovered && !viewport.HasOverlayInput()) {
            if (auto gathered = Gather(client, players); !gathered) {
                GameInputNoteLostEvents(viewport,
                                        events.Slice(eventIndex, events.Size() - eventIndex));
                return gathered;
            }
        }

        // IME 기록은 플레이어와 상관없이 지금 글자를 받는 편집 칸의 것이다. 게임에는 주지 않는다
        // (53.18절).
        if (event.type == input::InputEventType::TextInputMethod) {
            viewport.ProcessTextInput(event.textInputRecord);
            // 확정의 처리기가 플레이어를 지우거나 World를 바꿨을 수 있다.
            if (auto gathered = Gather(client, players); !gathered) {
                const usize next = eventIndex + 1;
                GameInputNoteLostEvents(viewport, events.Slice(next, events.Size() - next));
                return gathered;
            }

            continue;
        }

        const int32 pad = GameInputPadOf(event);
        const Player* target = nullptr;
        for (uint32 index = 0; index < players.count; ++index) {
            if (pad < 0 || players.items[index].controllerId == pad) {
                target = &players.items[index];
                break;
            }
        }

        InputRoute route = InputRoute::ToGame;
        // 처리기가 플레이어를 지우면 다시 모으며 target이 바뀌므로 handle을 먼저 복사한다.
        const ObjectHandle targetHandle = target != nullptr ? target->handle : ObjectHandle{};
        // 덮는 층은 플레이어가 없어도(월드 전환 중, 짝이 없는 패드) 받는다.
        const bool covered = viewport.HasOverlayInput();
        if (covered || (target != nullptr && target->screens != nullptr &&
                        static_cast<bool>(viewport.PlayerLayer(target->handle)))) {
            auto routed = covered ? viewport.RouteInput(targetHandle, event)
                                  : target->screens->RouteInput(event);
            if (routed) {
                route = routed.Value();
            } else if (covered && !GameInputIsWindowEvent(event.type)) {
                // 게임은 덮는 동안 입력을 받지 않는다. 처리하지 못한 사건도 마찬가지다.
                route = InputRoute::ToUi;
                Log::Warning(LogGameInputFilter,
                             "An input event could not be routed to the UI that covers the game: "
                             "{Error}; it is dropped",
                             ErrorCodeName(routed.Error()));
            } else {
                Log::Warning(LogGameInputFilter,
                             "An input event could not be routed to the game UI: {Error}; it goes "
                             "to the game",
                             ErrorCodeName(routed.Error()));
            }

            if (auto gathered = Gather(client, players); !gathered) {
                // 이 사건은 라우팅했지만 아직 알리지 않았다 — 이것부터 알린다.
                GameInputNoteLostEvents(viewport,
                                        events.Slice(eventIndex, events.Size() - eventIndex));
                return gathered;
            }
        }

        // 창 사건과 패드 상태는 라우팅 결과와 상관없이 viewport·UI에 알린다 — 대상 없음·라우팅
        // 실패·라우터 고르기 중 플레이어 제거 뒤에도 capture·hover·팝업이 남지 않고 다음 첫 패드
        // 누름을 놓치지 않게(51.6절 개정 27–29). 라우팅이 이미 알렸으면 결과가 같다.
        if (auto noted = viewport.NoteWindowEvent(targetHandle, event); !noted) {
            Log::Warning(LogGameInputFilter,
                         "A window event could not be reported to the game UI: {Error}",
                         ErrorCodeName(noted.Error()));
        }

        viewport.NoteGamepadState(targetHandle, event);

        input::InputEvent forwarded = event;
        if (DecideForGame(event, route != InputRoute::ToGame, forwarded)) {
            // 자리는 위에서 잡았다.
            (void)toGame.TryPushBack(forwarded);
        }
    }

    return Result<void>::Success();
}

Result<void> GameInputFilter::SyncScreens(GameInstanceClient& client) noexcept {
    Players players;
    if (auto gathered = Gather(client, players); !gathered) {
        return gathered;
    }

    // 플레이어마다 그 PC의 World 빌림 한 번 안에서 PC 쪽 의도를 적용한다. 교체 판정은 handle
    // 이라 PC를 이 프레임에 풀지 못해도 handle은 그대로 넘긴다(51.6절 "UG2b 세부" 빌림 순서 3).
    // Sync의 설정 적용이 UI 처리기(focus 잃음)를 부르고 그 처리기가 플레이어를 지울 수 있다 —
    // 두 번째 플레이어부터는 다시 모아 지금 있는 플레이어만 Sync한다.
    ObjectHandle pending[MaxPlayers];
    const uint32 pendingCount = players.count;
    for (uint32 index = 0; index < pendingCount; ++index) {
        pending[index] = players.items[index].handle;
    }

    for (uint32 order = 0; order < pendingCount; ++order) {
        if (order > 0) {
            if (auto gathered = Gather(client, players); !gathered) {
                return gathered;
            }
        }

        const Player* found = nullptr;
        for (uint32 index = 0; index < players.count; ++index) {
            if (players.items[index].handle == pending[order]) {
                found = &players.items[index];
                break;
            }
        }

        if (found == nullptr || found->screens == nullptr) {
            continue;
        }

        const Player& player = *found;
        bool synced = false;
        if (players.world != nullptr && !player.controller.IsNull()) {
            auto applied = players.world->With<PlayerController>(
                player.controller, [&player](PlayerController& controller) noexcept {
                    player.screens->Sync(player.controller, &controller);
                });
            synced = static_cast<bool>(applied);
        }

        if (!synced) {
            player.screens->Sync(player.controller, nullptr);
        }
    }

    return Result<void>::Success();
}

Result<void> GameInputFilter::FlushActionInput(GameInstanceClient& client) noexcept {
    Players players;
    if (auto gathered = Gather(client, players); !gathered) {
        return gathered;
    }

    actionFlushes_ -= actionFlushes_ != 0 ? 1 : 0;
    for (uint32 index = 0; index < players.count; ++index) {
        const ObjectHandle controller = players.items[index].controller;
        if (players.world != nullptr && !controller.IsNull()) {
            // PC가 이미 사라졌으면 비울 것도 없다.
            (void)players.world->With<PlayerController>(
                controller, [](PlayerController& value) noexcept { value.ActionInput().Flush(); });
        }
    }

    return Result<void>::Success();
}

Result<void> GameInputFilter::SendTouchControls(GameInstanceClient& client,
                                                GameViewportUi& viewport,
                                                Array<input::InputEvent>& toGame) noexcept {
    // Sync의 UI 처리기가 플레이어를 지웠을 수 있다.
    Players players;
    if (auto gathered = Gather(client, players); !gathered) {
        return gathered;
    }

    if (eventsLost_) {
        // 버려진 사건은 이 프레임에 남은 사건보다 뒤의 것이라 라우팅이 끝난 지금 놓는다.
        eventsLost_ = false;
        ForgetLostOwners();
        ReleaseTouchControls(viewport, players);
    }

    static_assert(KeyWords == ui::VirtualJoystickOutput::KeyWords &&
                  KeyWordBits == ui::VirtualJoystickOutput::KeyWordBits);
    VirtualInput next;
    // 지난 프레임에 보낸 눌림 가운데 그 사이 한 번 놓인 것이다(놓음을 먼저 보낸다).
    uint32 repressedButtons[input::MaxGamepads]{};
    uint64 repressedKeys[KeyWords]{};
    for (uint32 index = 0; index < players.count; ++index) {
        const Player& player = players.items[index];
        if (player.touchControls == nullptr) {
            continue;
        }

        // 손가락 사건은 첫 플레이어의 것이다. 다른 플레이어의 컨트롤이 위에 겹치면 가로챈다.
        if (index > 0) {
            player.touchControls->Withdraw(viewport);
            continue;
        }

        const ui::VirtualJoystickOutput output =
            player.touchControls->Update(viewport, player.mouseActsAsTouch);
        if (viewport.BlocksGameInput(player.handle)) {
            continue;
        }

        for (uint32 word = 0; word < KeyWords; ++word) {
            next.keys[word] |= output.keys[word];
            repressedKeys[word] |= output.repressedKeys[word];
        }

        if (!output.gamepad.connected) {
            continue;
        }

        if (player.controllerId < 0 ||
            static_cast<uint32>(player.controllerId) >= input::MaxGamepads) {
            if (!warnedController_) {
                warnedController_ = true;
                Log::Warning(LogGameInputFilter,
                             "The touch controls of controller {Controller} have no gamepad slot; "
                             "their gamepad keys are not sent",
                             player.controllerId);
            }

            continue;
        }

        const uint32 pad = static_cast<uint32>(player.controllerId);
        next.pads[pad].connected = true;
        next.pads[pad].buttons |= output.gamepad.buttons;
        next.axes[pad] |= output.virtualAxes;
        repressedButtons[pad] |= output.repressedButtons;
        for (uint32 axis = 0; axis < input::GamepadAxisCount; ++axis) {
            if ((output.virtualAxes & (uint32{1} << axis)) != 0) {
                next.pads[pad].axes[axis] = output.gamepad.axes[axis];
            }
        }
    }

    // 먼저 보낼 사건을 세어 자리를 한 번에 잡는다. 반만 보낸 프레임이 없게 한다.
    usize count = 0;
    for (uint32 pad = 0; pad < input::MaxGamepads; ++pad) {
        repressedButtons[pad] &= sent_.pads[pad].buttons & next.pads[pad].buttons;
        count += next.pads[pad].connected || sent_.pads[pad].connected ? 1 : 0;
        count += repressedButtons[pad] != 0 ? 1 : 0;
    }

    for (uint32 word = 0; word < KeyWords; ++word) {
        repressedKeys[word] &= sent_.keys[word] & next.keys[word];
        count += static_cast<usize>(
            platform::PlatformMath::PopCount64(sent_.keys[word] ^ next.keys[word]));
        count += static_cast<usize>(platform::PlatformMath::PopCount64(repressedKeys[word])) * 2;
    }

    if (auto reserved = toGame.TryReserve(toGame.Size() + count); !reserved) {
        return reserved;
    }

    for (uint32 pad = 0; pad < input::MaxGamepads; ++pad) {
        const auto index = static_cast<uint8>(pad);
        if (repressedButtons[pad] != 0) {
            input::GamepadSnapshot lifted = next.pads[pad];
            lifted.buttons &= ~repressedButtons[pad];
            (void)toGame.TryPushBack(
                input::InputEvent::VirtualGamepad(index, lifted, next.axes[pad]));
        }

        if (next.pads[pad].connected || sent_.pads[pad].connected) {
            (void)toGame.TryPushBack(
                input::InputEvent::VirtualGamepad(index, next.pads[pad], next.axes[pad]));
        }
    }

    for (usize key = 0; key < input::KeyCount; ++key) {
        const usize word = key / KeyWordBits;
        const uint64 bit = uint64{1} << (key % KeyWordBits);
        const bool down = (next.keys[word] & bit) != 0;
        const bool wasDown = (sent_.keys[word] & bit) != 0;
        const bool repressed = (repressedKeys[word] & bit) != 0;
        // 실제 키보드가 게임에서 누르고 있는 키는 눌림이 이어진다. 놓음은 실제 키가 보낸다.
        if (keys_[key] == PressOwner::Game || (down == wasDown && !repressed)) {
            continue;
        }

        const auto named = static_cast<input::Key>(key);
        if (wasDown) {
            (void)toGame.TryPushBack(input::InputEvent::KeyUp(named));
        }

        if (down) {
            (void)toGame.TryPushBack(input::InputEvent::KeyDown(named));
        }
    }

    sent_ = next;
    return Result<void>::Success();
}

bool GameInputFilter::IsVirtualKeyDown(usize key) const noexcept {
    return (sent_.keys[key / KeyWordBits] & (uint64{1} << (key % KeyWordBits))) != 0;
}

Result<void> GameInputFilter::Gather(GameInstanceClient& client, Players& players) noexcept {
    players.count = 0;
    players.world = nullptr;
    bool overflow = false;
    auto gathered = client.WithInstance([&](GameInstance& instance) noexcept {
        players.world = instance.CurrentWorld();
        const uint32 total = instance.LocalPlayerCount();
        for (uint32 index = 0; index < total; ++index) {
            if (players.count == MaxPlayers) {
                overflow = true;
                break;
            }

            const ObjectHandle handle = instance.LocalPlayerAt(index);
            Player& player = players.items[players.count];
            auto read = instance.WithLocalPlayer(handle, [&](LocalPlayer& local) noexcept {
                player.handle = handle;
                player.screens = local.GetSubsystem<PlayerScreenUi>();
                player.touchControls = local.GetSubsystem<PlayerTouchControls>();
                player.mouseActsAsTouch =
                    local.Input() != nullptr && local.Input()->IsMouseTouchEmulation();
                player.controller = local.PlayerControllerHandle();
                player.controllerId = local.ControllerId();
            });
            if (read) {
                ++players.count;
            }
        }
    });
    if (!gathered) {
        players.count = 0;
        players.world = nullptr;
        return gathered;
    }

    if (overflow && !warnedPlayers_) {
        warnedPlayers_ = true;
        Log::Warning(LogGameInputFilter,
                     "The game input filter handles {Count} local players; the others get their "
                     "input without the UI",
                     MaxPlayers);
    }

    return Result<void>::Success();
}

void GameInputFilter::NoteEventsLost() noexcept {
    eventsLost_ = true;
}

void GameInputFilter::Reset() noexcept {
    ClearOwners();
    // 보낸 값의 기억은 둔다. 다음 Filter가 터치 조작을 놓으면서 그 놓음을 보낸다.
    releaseHeld_ = true;
}

void GameInputFilter::ForgetLostOwners() noexcept {
    // UI가 가진 키는 남긴다. 이어지는 자동 반복이 게임에 새 누름으로 가지 않게 한다.
    for (auto& owner : keys_) {
        if (owner == PressOwner::Game) {
            owner = PressOwner::None;
        }
    }

    for (auto& owner : mouseButtons_) {
        owner = PressOwner::None;
    }

    for (auto& owner : touches_) {
        owner = PressOwner::None;
    }
}

usize GameInputFilter::HeldByGame() const noexcept {
    usize held = 0;
    for (const PressOwner owner : keys_) {
        held += owner == PressOwner::Game ? 1 : 0;
    }

    for (const PressOwner owner : mouseButtons_) {
        held += owner == PressOwner::Game ? 1 : 0;
    }

    for (const PressOwner owner : touches_) {
        held += owner == PressOwner::Game ? 1 : 0;
    }

    for (uint32 pad = 0; pad < input::MaxGamepads; ++pad) {
        held += padGame_[pad] != 0 || padMoved_[pad] ? 1 : 0;
    }

    return held;
}

void GameInputFilter::ReleaseForOverlay(GameViewportUi& viewport,
                                        Array<input::InputEvent>& toGame) noexcept {
    if (!viewport.TakeOverlayInputBegan()) {
        return;
    }

    actionFlushes_ = OverlayActionFlushes;
    // 자리는 부른 쪽이 잡았다. 주인을 UI로 두면 반복과 진짜 놓음이 게임에 가지 않고, 놓은 뒤의 다음
    // 누름은 새 누름이다.
    for (usize key = 0; key < input::KeyCount; ++key) {
        if (keys_[key] != PressOwner::Game) {
            continue;
        }

        keys_[key] = PressOwner::Ui;
        // 화면 단추가 같은 키를 누르고 있으면 그 놓음은 SendTouchControls가 보낸다.
        if (!IsVirtualKeyDown(key)) {
            (void)toGame.TryPushBack(input::InputEvent::KeyUp(static_cast<input::Key>(key)));
        }
    }

    for (usize button = 0; button < static_cast<usize>(input::MouseButton::Count); ++button) {
        if (mouseButtons_[button] == PressOwner::Game) {
            mouseButtons_[button] = PressOwner::Ui;
            (void)toGame.TryPushBack(
                input::InputEvent::MouseUp(static_cast<input::MouseButton>(button)));
        }
    }

    for (uint32 touch = 0; touch < input::MaxTouches; ++touch) {
        if (touches_[touch] == PressOwner::Game) {
            touches_[touch] = PressOwner::Ui;
            const Vec2 position = touchPositions_[touch];
            (void)toGame.TryPushBack(input::InputEvent::TouchEnded(static_cast<uint8>(touch),
                                                                   position.x, position.y, true));
        }
    }

    for (uint32 pad = 0; pad < input::MaxGamepads; ++pad) {
        if (padGame_[pad] == 0 && !padMoved_[pad]) {
            continue;
        }

        // 연결은 그대로 두고 단추와 축만 놓는다.
        input::GamepadSnapshot released;
        released.connected = true;
        (void)toGame.TryPushBack(input::InputEvent::Gamepad(static_cast<uint8>(pad), released));
        padUi_[pad] |= padGame_[pad];
        padGame_[pad] = 0;
        padMoved_[pad] = false;
    }
}

void GameInputFilter::ReleaseTouchControls(GameViewportUi& viewport,
                                           const Players& players) noexcept {
    for (uint32 index = 0; index < players.count; ++index) {
        if (players.items[index].touchControls != nullptr) {
            players.items[index].touchControls->ReleaseHeld(viewport);
        }
    }
}

void GameInputFilter::ClearOwners() noexcept {
    for (auto& owner : keys_) {
        owner = PressOwner::None;
    }

    for (auto& owner : mouseButtons_) {
        owner = PressOwner::None;
    }

    for (auto& owner : touches_) {
        owner = PressOwner::None;
    }

    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        padButtons_[index] = 0;
        padUi_[index] = 0;
        padGame_[index] = 0;
        padMoved_[index] = false;
    }
}

bool GameInputFilter::FollowOwner(PressOwner& owner, bool press, bool release, bool toUi) noexcept {
    bool toGame = !toUi;
    if (owner != PressOwner::None) {
        // 반복·놓음·놓음 없는 다시 누름은 주인을 따른다(라우터 결과와 상관없다).
        toGame = owner == PressOwner::Game;
    } else if (press) {
        owner = toUi ? PressOwner::Ui : PressOwner::Game;
    }

    if (release) {
        owner = PressOwner::None;
    }

    return toGame;
}

bool GameInputFilter::DecideForGame(const input::InputEvent& event, bool toUi,
                                    input::InputEvent& forwarded) noexcept {
    using input::InputEventType;
    switch (event.type) {
    case InputEventType::KeyDown:
    case InputEventType::KeyUp: {
        const usize key = static_cast<usize>(event.key);
        if (key >= input::KeyCount) {
            return !toUi;
        }

        const bool release = event.type == InputEventType::KeyUp;
        const bool forward =
            FollowOwner(keys_[key], event.type == InputEventType::KeyDown, release, toUi);
        // 화면 단추가 같은 키를 누르고 있으면 눌림이 이어진다. 놓음은 화면 단추가 보낸다.
        return forward && !(release && IsVirtualKeyDown(key));
    }

    case InputEventType::MouseDown:
    case InputEventType::MouseUp: {
        const usize button = static_cast<usize>(event.mouseButton);
        if (button >= static_cast<usize>(input::MouseButton::Count)) {
            return !toUi;
        }

        return FollowOwner(mouseButtons_[button], event.type == InputEventType::MouseDown,
                           event.type == InputEventType::MouseUp, toUi);
    }

    case InputEventType::TouchBegan:
    case InputEventType::TouchMoved:
    case InputEventType::TouchEnded: {
        if (event.touchIndex >= input::MaxTouches) {
            return !toUi;
        }

        touchPositions_[event.touchIndex] = Vec2(event.x, event.y);
        return FollowOwner(touches_[event.touchIndex], event.type == InputEventType::TouchBegan,
                           event.type == InputEventType::TouchEnded, toUi);
    }

    case InputEventType::GamepadState: {
        const uint32 index = event.gamepadIndex;
        if (index >= input::MaxGamepads) {
            return !toUi;
        }

        const uint32 buttons = event.gamepad.connected ? event.gamepad.buttons : 0;
        const uint32 pressed = buttons & ~padButtons_[index];
        const uint32 released = padButtons_[index] & ~buttons;
        padUi_[index] &= ~released;
        padGame_[index] &= ~released;
        if (toUi) {
            padUi_[index] |= pressed;
        } else {
            padGame_[index] |= pressed;
        }

        padButtons_[index] = buttons;
        if (toUi) {
            // 게임에는 같은 패드의 상태를 주되 게임이 주인인 눌린 단추만 남기고 축은 0이다(게임
            // 누름의 놓음은 가고, UI 누름은 게임의 새 누름이 되지 않는다).
            forwarded.gamepad.buttons = buttons & padGame_[index];
            for (float& axis : forwarded.gamepad.axes) {
                axis = 0.0f;
            }
        } else {
            forwarded.gamepad.buttons = buttons & ~padUi_[index];
        }

        padMoved_[index] = false;
        for (const float axis : forwarded.gamepad.axes) {
            padMoved_[index] = padMoved_[index] || (event.gamepad.connected && axis != 0.0f);
        }

        return true;
    }

    case InputEventType::FocusLost:
        // 창이 눌린 것을 모두 놓은 것으로 처리한다 — 주인 기록도 비운다.
        ClearOwners();
        // InputState도 이때 가상 상태를 비운다. 그 뒤의 값은 새 누름이다.
        sent_ = VirtualInput{};
        return !toUi;
    default:
        return !toUi;
    }
}

} // namespace rocks
