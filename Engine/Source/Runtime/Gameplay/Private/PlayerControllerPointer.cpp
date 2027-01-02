// PlayerController가 마우스와 손가락의 누름·놓음·들어옴·나감을 World의 Actor와 컴포넌트에 보낸다
// (Docs/Design/TouchInput.ko.md 5.5절).
#include <Gameplay/PlayerController.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/ScreenHitTarget.h>
#include <InputActions/InputKey.h>
#include <World/Pointer/PointerDispatch.h>
#include <World/World.h>

namespace rocks {

namespace {

// clickKeys가 비었을 때 쓰는 단추다(UE ClickEventKeys 기본).
constexpr input::InputKey DefaultClickKey =
    input::InputKey::FromMouseButton(input::MouseButton::Left);

static_assert(input::MaxTouches <= 32);

// keys에서 key를 뺀다. 있었으면 참이다.
bool TakeScreenKey(Array<input::InputKey>& keys, input::InputKey key) noexcept {
    bool found = false;
    for (usize index = keys.Size(); index > 0; --index) {
        if (keys[index - 1] == key) {
            found = true;
            (void)keys.TryRemoveAt(index - 1);
        }
    }

    return found;
}

} // namespace

// 마우스 단추를 알릴 곳이다.
struct PlayerController::MouseDispatch {
    // World에서 가리킨 것이다. clicks가 참일 때만 쓴다.
    PointerHit world;
    ScreenPointer pointer;
    bool asksScreen = false;
    // World의 것에도 알린다(enableClickEvents).
    bool clicks = false;
};

ScreenHitTarget* PlayerController::FindScreenHitTarget() const noexcept {
    const auto* const gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    return gameplay != nullptr ? gameplay->GetScreenHitTarget() : nullptr;
}

void PlayerController::CancelScreenHits() noexcept {
    screenKeys_.Clear();
    if (FindScreenHitTarget() == nullptr) {
        return;
    }

    const auto cancel = [this](const ScreenPointer& pointer) noexcept {
        if (ScreenHitTarget* const screen = FindScreenHitTarget(); screen != nullptr) {
            screen->CancelScreen(*this, pointer);
        }
    };
    for (uint32 finger = 0; finger < input::MaxTouches; ++finger) {
        cancel({.source = PointerHitSource::Touch,
                .finger = static_cast<uint8>(finger),
                .position = {playerInput_.TouchX(finger), playerInput_.TouchY(finger)}});
    }

    cancel({.source = PointerHitSource::Mouse,
            .finger = 0,
            .position = {playerInput_.MouseX(), playerInput_.MouseY()}});
}

bool PlayerController::PressScreenKey(input::InputKey key, const ScreenPointer& pointer) noexcept {
    (void)TakeScreenKey(takenKeys_, key);
    if (FindScreenHitTarget() == nullptr || !pointer.isOver) {
        return false;
    }

    auto kept = takenKeys_.TryReserve(takenKeys_.Size() + 1);
    if (kept) {
        kept = screenKeys_.TryPushBack(key);
    }

    if (!kept) {
        // 놓음을 지킬 수 없는 누름은 영역에도 Actor에도 알리지 않는다. 무엇이 덮였는지 모른다.
        Log::Error(LogGameplay, "A click on the screen is lost: {Error}",
                   ErrorCodeName(kept.Error()));
        return true;
    }

    const bool taken = FindScreenHitTarget()->PressScreen(*this, pointer, key);
    if (taken) {
        // 자리를 잡아 두었다.
        (void)takenKeys_.TryPushBack(key);
    }

    return taken;
}

PointerHit PlayerController::TracePointer(PointerHitSource source, uint32 finger,
                                          Vec2 pixel) const noexcept {
    PointerHit pointer;
    pointer.source = source;
    pointer.finger = static_cast<uint8>(finger);
    pointer.controller = Handle();
    // 맞힌 것이 없으면 빈 hit다. 겹침은 가리킨 것으로 보지 않는다.
    if (!HitResultAtScreenPosition(pixel, QueryFilter::ByChannel(clickTraceChannel), true,
                                   pointer.hit)) {
        pointer.hit = HitResult{};
    }

    return pointer;
}

void PlayerController::LeavePointer(PointerTarget& target, PointerHitSource source,
                                    uint32 finger) noexcept {
    if (target.IsNull()) {
        return;
    }

    PointerHit pointer;
    pointer.source = source;
    pointer.finger = static_cast<uint8>(finger);
    pointer.controller = Handle();
    target = DispatchPointerOver(GetWorld(), target, pointer);
}

void PlayerController::DispatchFinger(uint32 finger, bool canPoint, bool asksScreen) noexcept {
    PointerTarget& target = fingerTargets_[finger];
    const bool down = playerInput_.IsTouchDown(finger);
    const bool began = playerInput_.WasTouchBegan(finger);
    const bool ended = playerInput_.WasTouchEnded(finger);
    // 끝을 받지 못하고 사라진 손가락(입력 소스를 바꿨거나 Tick이 꺼져 있었다)도 가리키지 않는다.
    const bool over = canPoint && enableTouchOverEvents && (down || began || ended);
    const bool buttons = canPoint && enableTouchEvents && (began || ended);
    if (!over) {
        LeavePointer(target, PointerHitSource::Touch, finger);
    }

    const Vec2 position(playerInput_.TouchX(finger), playerInput_.TouchY(finger));
    ScreenPointer at{.source = PointerHitSource::Touch,
                     .finger = static_cast<uint8>(finger),
                     .position = position,
                     .isOver = true};
    const uint32 fingerBit = 1u << finger;
    const auto findScreen = [&]() noexcept { return asksScreen ? FindScreenHitTarget() : nullptr; };
    if (!down && !began && !ended) {
        takenFingers_ &= ~fingerBit;
        if (ScreenHitTarget* const screen = findScreen(); screen != nullptr) {
            screen->CancelScreen(*this, at);
        }

        asksScreen = false;
    }

    if (!over && !buttons && !asksScreen) {
        return;
    }

    World& world = GetWorld();
    PointerHit pointer;
    if (over || buttons) {
        pointer = TracePointer(PointerHitSource::Touch, finger, position);
    }

    // 눌림 영역이 가져가면 World의 것을 가리키지 않는다.
    const auto point = [&]() noexcept {
        ScreenHitTarget* const screen = findScreen();
        if (screen != nullptr && screen->MoveOverScreen(*this, at)) {
            LeavePointer(target, PointerHitSource::Touch, finger);
        } else if (over) {
            target = DispatchPointerOver(world, target, pointer);
        }
    };
    const auto press = [&]() noexcept {
        // 한 프레임 안에 옮겼어도 닿은 자리의 것을 누른다(UE InputTouch는 사건마다 판정한다).
        const Vec2 start(playerInput_.TouchStartX(finger), playerInput_.TouchStartY(finger));
        ScreenPointer touched = at;
        touched.position = start;
        ScreenHitTarget* const screen = findScreen();
        const bool taken = screen != nullptr && screen->PressScreen(*this, touched, {});
        takenFingers_ = taken ? takenFingers_ | fingerBit : takenFingers_ & ~fingerBit;
        if (buttons && !taken) {
            DispatchPointerButton(
                world,
                start == position ? pointer : TracePointer(PointerHitSource::Touch, finger, start),
                false);
        }

        point();
    };
    const auto release = [&]() noexcept {
        // 프레임 사이에 다른 곳으로 옮겨 가서 놓았으면 옮긴 것을 먼저 알린다.
        point();
        const bool cancelled = playerInput_.WasTouchCancelled(finger);
        bool taken = (takenFingers_ & fingerBit) != 0;
        takenFingers_ &= ~fingerBit;
        if (ScreenHitTarget* const screen = findScreen(); screen != nullptr) {
            taken = screen->ReleaseScreen(*this, at, {}, cancelled) || taken;
        }

        if (buttons && !taken) {
            pointer.cancelled = cancelled;
            DispatchPointerButton(world, pointer, true);
            pointer.cancelled = false;
        }

        if (ScreenHitTarget* const screen = findScreen(); screen != nullptr) {
            ScreenPointer lifted = at;
            lifted.isOver = false;
            (void)screen->MoveOverScreen(*this, lifted);
        }

        LeavePointer(target, PointerHitSource::Touch, finger);
    };

    if (ended && down) {
        release();
    }

    if (began) {
        press();
    } else if (down) {
        point();
    }

    if (ended && !down) {
        release();
    }
}

void PlayerController::DispatchClickKey(input::InputKey key, const MouseDispatch& mouse) noexcept {
    const input::KeySample sample = input::ReadKey(playerInput_, gamepad_, key);
    if (!sample.pressed && !sample.released) {
        return;
    }

    PointerHit pointer = mouse.world;
    if (NamePool* names = GetWorld().Objects().Names(); names != nullptr) {
        if (auto name = names->TryIntern(input::InputKeyName(key)); name) {
            pointer.key = name.Value();
        }
    }

    const auto release = [&]() noexcept {
        (void)TakeScreenKey(screenKeys_, key);
        bool taken = TakeScreenKey(takenKeys_, key);
        ScreenHitTarget* const screen = mouse.asksScreen ? FindScreenHitTarget() : nullptr;
        if (screen != nullptr) {
            taken = screen->ReleaseScreen(*this, mouse.pointer, key, sample.cancelled) || taken;
        }

        if (mouse.clicks && !taken) {
            pointer.cancelled = sample.cancelled;
            DispatchPointerButton(GetWorld(), pointer, true);
            pointer.cancelled = false;
        }
    };

    if (sample.released && sample.down) {
        release();
    }

    if (sample.pressed) {
        (void)TakeScreenKey(takenKeys_, key);
        const bool taken = mouse.asksScreen && PressScreenKey(key, mouse.pointer);
        if (mouse.clicks && !taken) {
            DispatchPointerButton(GetWorld(), pointer, false);
        }
    }

    if (sample.released && !sample.down) {
        release();
    }
}

void PlayerController::DispatchMouse(bool canPoint, bool asksScreen) noexcept {
    canPoint = canPoint && playerInput_.HasMousePosition();
    const bool visible = canPoint && sceneView_.cursorOverWorld;
    const bool over = visible && enableMouseOverEvents;
    MouseDispatch mouse;
    mouse.pointer = {.source = PointerHitSource::Mouse,
                     .finger = 0,
                     .position = {playerInput_.MouseX(), playerInput_.MouseY()},
                     .isOver = visible};
    mouse.asksScreen = asksScreen;
    mouse.clicks = canPoint && enableClickEvents;
    if (over || mouse.clicks) {
        mouse.world = TracePointer(PointerHitSource::Mouse, 0, mouse.pointer.position);
    }

    // 손가락처럼 누름이 들어옴보다 먼저다(UE도 단추는 사건이 온 때, 들어옴은 뒤의 Tick에서 한다).
    if (mouse.clicks || asksScreen) {
        DispatchClicks(mouse);
    }

    ScreenHitTarget* const screen = asksScreen ? FindScreenHitTarget() : nullptr;
    const bool taken = screen != nullptr && screen->MoveOverScreen(*this, mouse.pointer);
    if (over && !taken) {
        mouseTarget_ = DispatchPointerOver(GetWorld(), mouseTarget_, mouse.world);
    } else {
        LeavePointer(mouseTarget_, PointerHitSource::Mouse, 0);
    }
}

void PlayerController::DispatchClicks(const MouseDispatch& mouse) noexcept {
    const bool isDefault = clickKeys.IsEmpty();
    if (isDefault) {
        DispatchClickKey(DefaultClickKey, mouse);
    }

    // 처리기가 clickKeys를 바꿀 수 있으므로 번호로 돈다.
    for (usize index = 0; !isDefault && index < clickKeys.Size(); ++index) {
        auto key = input::ParseInputKey(clickKeys[index].View());
        if (key) {
            DispatchClickKey(key.Value(), mouse);
        } else if (!warnedClickKey_) {
            warnedClickKey_ = true;
            Log::Warning(LogGameplay, "The click key {Key} does not exist",
                         clickKeys[index].View());
        }
    }

    // 누른 뒤 clickKeys에서 빠졌거나 놓음을 받지 못한 키를 끝낸다. 받은 쪽이 목록을 비울 수 있다.
    for (usize index = screenKeys_.Size(); mouse.asksScreen && index > 0; --index) {
        if (index > screenKeys_.Size()) {
            continue;
        }

        const input::InputKey key = screenKeys_[index - 1];
        const input::KeySample sample = input::ReadKey(playerInput_, gamepad_, key);
        if (!sample.down) {
            (void)screenKeys_.TryRemoveAt(index - 1);
            (void)TakeScreenKey(takenKeys_, key);
            if (ScreenHitTarget* const screen = FindScreenHitTarget(); screen != nullptr) {
                (void)screen->ReleaseScreen(*this, mouse.pointer, key,
                                            !sample.released || sample.cancelled);
            }
        }
    }
}

void PlayerController::LeavePointers() noexcept {
    CancelScreenHits();
    takenKeys_.Clear();
    takenFingers_ = 0;
    for (uint32 finger = 0; finger < input::MaxTouches; ++finger) {
        LeavePointer(fingerTargets_[finger], PointerHitSource::Touch, finger);
    }

    LeavePointer(mouseTarget_, PointerHitSource::Mouse, 0);
}

void PlayerController::DispatchPointers() noexcept {
    const bool canPoint = hasSceneView_ && inputSource_ != nullptr && IsLocalController();
    // 보이지 않는 영역은 누를 수 없다.
    const bool asksScreen = canPoint && !isGameUiHidden_ && FindScreenHitTarget() != nullptr;
    if (!asksScreen) {
        CancelScreenHits();
    }

    for (uint32 finger = 0; finger < input::MaxTouches; ++finger) {
        DispatchFinger(finger, canPoint, asksScreen);
    }

    DispatchMouse(canPoint, asksScreen);
}

} // namespace rocks
