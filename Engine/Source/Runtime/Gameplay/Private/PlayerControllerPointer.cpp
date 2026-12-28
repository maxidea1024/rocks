// PlayerController가 마우스와 손가락의 누름·놓음·들어옴·나감을 World의 Actor와 컴포넌트에 보낸다
// (Docs/Design/TouchInput.ko.md 5.5절).
#include <Gameplay/PlayerController.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/GameplayTypes.h>
#include <InputActions/InputKey.h>
#include <World/Pointer/PointerDispatch.h>
#include <World/World.h>

namespace rocks {

namespace {

// clickKeys가 비었을 때 쓰는 단추다(UE ClickEventKeys 기본).
constexpr input::InputKey DefaultClickKey =
    input::InputKey::FromMouseButton(input::MouseButton::Left);

} // namespace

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

void PlayerController::DispatchFinger(uint32 finger, bool canPoint) noexcept {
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

    if (!over && !buttons) {
        return;
    }

    World& world = GetWorld();
    const Vec2 position(playerInput_.TouchX(finger), playerInput_.TouchY(finger));
    PointerHit pointer = TracePointer(PointerHitSource::Touch, finger, position);
    const auto press = [&]() noexcept {
        if (buttons) {
            // 한 프레임 안에 옮겼어도 닿은 자리의 것을 누른다(UE InputTouch는 사건마다 판정한다).
            const Vec2 start(playerInput_.TouchStartX(finger), playerInput_.TouchStartY(finger));
            DispatchPointerButton(
                world,
                start == position ? pointer : TracePointer(PointerHitSource::Touch, finger, start),
                false);
        }

        if (over) {
            target = DispatchPointerOver(world, target, pointer);
        }
    };
    const auto release = [&]() noexcept {
        // 프레임 사이에 다른 곳으로 옮겨 가서 놓았으면 옮긴 것을 먼저 알린다.
        if (over) {
            target = DispatchPointerOver(world, target, pointer);
        }

        if (buttons) {
            pointer.cancelled = playerInput_.WasTouchCancelled(finger);
            DispatchPointerButton(world, pointer, true);
            pointer.cancelled = false;
        }

        LeavePointer(target, PointerHitSource::Touch, finger);
    };

    if (ended && down) {
        release();
    }

    if (began) {
        press();
    } else if (over && down) {
        target = DispatchPointerOver(world, target, pointer);
    }

    if (ended && !down) {
        release();
    }
}

void PlayerController::DispatchClickKey(input::InputKey key, const PointerHit& at) noexcept {
    const input::KeySample sample = input::ReadKey(playerInput_, gamepad_, key);
    if (!sample.pressed && !sample.released) {
        return;
    }

    PointerHit pointer = at;
    if (NamePool* names = GetWorld().Objects().Names(); names != nullptr) {
        if (auto name = names->TryIntern(input::InputKeyName(key)); name) {
            pointer.key = name.Value();
        }
    }

    const auto release = [&]() noexcept {
        pointer.cancelled = sample.cancelled;
        DispatchPointerButton(GetWorld(), pointer, true);
        pointer.cancelled = false;
    };

    if (sample.released && sample.down) {
        release();
    }

    if (sample.pressed) {
        DispatchPointerButton(GetWorld(), pointer, false);
    }

    if (sample.released && !sample.down) {
        release();
    }
}

void PlayerController::DispatchMouse(bool canPoint) noexcept {
    canPoint = canPoint && playerInput_.HasMousePosition();
    const bool over = canPoint && enableMouseOverEvents && sceneView_.cursorOverWorld;
    const bool clicks = canPoint && enableClickEvents;
    PointerHit pointer;
    if (over || clicks) {
        pointer = TracePointer(PointerHitSource::Mouse, 0,
                               Vec2(playerInput_.MouseX(), playerInput_.MouseY()));
    }

    // 손가락처럼 누름이 들어옴보다 먼저다(UE도 단추는 사건이 온 때, 들어옴은 뒤의 Tick에서 한다).
    if (clicks) {
        DispatchClicks(pointer);
    }

    if (over) {
        mouseTarget_ = DispatchPointerOver(GetWorld(), mouseTarget_, pointer);
    } else {
        LeavePointer(mouseTarget_, PointerHitSource::Mouse, 0);
    }
}

void PlayerController::DispatchClicks(const PointerHit& pointer) noexcept {
    if (clickKeys.IsEmpty()) {
        DispatchClickKey(DefaultClickKey, pointer);
        return;
    }

    // 처리기가 clickKeys를 바꿀 수 있으므로 번호로 돈다.
    for (usize index = 0; index < clickKeys.Size(); ++index) {
        auto key = input::ParseInputKey(clickKeys[index].View());
        if (key) {
            DispatchClickKey(key.Value(), pointer);
        } else if (!warnedClickKey_) {
            warnedClickKey_ = true;
            Log::Warning(LogGameplay, "The click key {Key} does not exist",
                         clickKeys[index].View());
        }
    }
}

void PlayerController::LeavePointers() noexcept {
    for (uint32 finger = 0; finger < input::MaxTouches; ++finger) {
        LeavePointer(fingerTargets_[finger], PointerHitSource::Touch, finger);
    }

    LeavePointer(mouseTarget_, PointerHitSource::Mouse, 0);
}

void PlayerController::DispatchPointers() noexcept {
    const bool canPoint = hasSceneView_ && inputSource_ != nullptr && IsLocalController();
    for (uint32 finger = 0; finger < input::MaxTouches; ++finger) {
        DispatchFinger(finger, canPoint);
    }

    DispatchMouse(canPoint);
}

} // namespace rocks
