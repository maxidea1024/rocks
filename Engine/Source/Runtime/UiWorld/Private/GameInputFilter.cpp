#include <UiWorld/GameInputFilter.h>

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/PlayerScreenUi.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogGameInputFilter{"UiWorld"};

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
void GameInputNoteWindowEvents(GameViewportUi& viewport,
                               Span<const input::InputEvent> events) noexcept {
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

    return SyncPlayers(client);
}

Result<void> GameInputFilter::Route(GameInstanceClient& client, GameViewportUi& viewport,
                                    Span<const input::InputEvent> events,
                                    Array<input::InputEvent>& toGame) noexcept {
    // 할당 실패가 UI 부작용 앞에서만 나도록 게임 몫 자리를 먼저 잡는다(한 사건은 많아야 하나다).
    if (auto reserved = toGame.TryReserve(toGame.Size() + events.Size()); !reserved) {
        GameInputNoteWindowEvents(viewport, events);
        return reserved;
    }

    // 1. GameInstance 빌림 안에서 플레이어를 모으고 나온다(UI 처리기가 엔진·GameInstance 빌림을
    // 쓸 수 있다 — 51.6절 UG2a 7항).
    Players players;
    if (auto gathered = Gather(client, players); !gathered) {
        GameInputNoteWindowEvents(viewport, events);
        return gathered;
    }

    // 2. 사건마다 빌림 없이 UI로 보내고 게임 몫을 정한다. 처리기가 플레이어를 지우거나 World를
    // 바꿀 수 있으므로 UI로 보낸 뒤에는 다시 모은다.
    for (usize eventIndex = 0; eventIndex < events.Size(); ++eventIndex) {
        const input::InputEvent& event = events[eventIndex];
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
        if (target != nullptr && target->screens != nullptr &&
            static_cast<bool>(viewport.PlayerLayer(target->handle))) {
            auto routed = target->screens->RouteInput(event);
            if (routed) {
                route = routed.Value();
            } else {
                Log::Warning(LogGameInputFilter,
                             "An input event could not be routed to the game UI: {Error}; it goes "
                             "to the game",
                             ErrorCodeName(routed.Error()));
            }

            if (auto gathered = Gather(client, players); !gathered) {
                // 이 사건은 라우팅했지만 아직 알리지 않았다 — 이것부터 알린다.
                GameInputNoteWindowEvents(viewport,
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

Result<void> GameInputFilter::SyncPlayers(GameInstanceClient& client) noexcept {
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

void GameInputFilter::Reset() noexcept {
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

        return FollowOwner(keys_[key], event.type == InputEventType::KeyDown,
                           event.type == InputEventType::KeyUp, toUi);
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

        return true;
    }

    case InputEventType::FocusLost:
        // 창이 눌린 것을 모두 놓은 것으로 처리한다 — 주인 기록도 비운다.
        Reset();
        return !toUi;
    default:
        return !toUi;
    }
}

} // namespace rocks
