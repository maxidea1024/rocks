#include <Core/Math/MathUtility.h>
#include <UiScreens/VirtualJoystickState.h>

namespace rocks::ui {

namespace {

// 길이 값의 기준 너비다(UE GetScaleFactor의 DesiredWidth).
constexpr float VirtualJoystickReferenceSize = 1024.0f;
// 불투명도가 목표에 다가가는 비율(초당)이다(UE OPACITY_LERP_RATE).
constexpr float VirtualJoystickOpacityRate = 3.0f;
// 엄지가 이보다 가운데에 가까우면(반지름 대비 거리 제곱) 0으로 본다(UE SMALL_NUMBER).
constexpr float VirtualJoystickCenterTolerance = 1.0e-8f;
constexpr float VirtualJoystickMillisecondsPerSecond = 1000.0f;

float VirtualJoystickSeconds(float milliseconds) noexcept {
    return milliseconds / VirtualJoystickMillisecondsPerSecond;
}

// 에셋의 위치·크기 값 하나를 화면 단위로 푼다(UE ResolveRelativePosition).
float VirtualJoystickResolve(float value, float extent, float scale) noexcept {
    // 먼 쪽 가장자리에서 잰 길이.
    if (value < -1.0f) {
        return extent + value * scale;
    }

    // 먼 쪽 가장자리에서 잰 비율.
    if (value < 0.0f) {
        return extent + value * extent;
    }

    return value <= 1.0f ? value * extent : value * scale;
}

Vec2 VirtualJoystickResolve(Vec2 value, Vec2 size, float scale) noexcept {
    return Vec2{VirtualJoystickResolve(value.x, size.x, scale),
                VirtualJoystickResolve(value.y, size.y, scale)};
}

bool VirtualJoystickContains(Vec2 center, Vec2 boxSize, Vec2 position) noexcept {
    return boxSize.x > 0.0f && boxSize.y > 0.0f &&
           math::Abs(position.x - center.x) <= boxSize.x * 0.5f &&
           math::Abs(position.y - center.y) <= boxSize.y * 0.5f;
}

// 상자가 화면 안에 들도록 중심을 민다. 화면보다 큰 상자는 그대로 둔다(UE AlignBoxIntoScreen).
Vec2 VirtualJoystickAlign(Vec2 center, Vec2 boxSize, Vec2 screen) noexcept {
    if (boxSize.x > screen.x || boxSize.y > screen.y) {
        return center;
    }

    const Vec2 half = boxSize * 0.5f;
    return Vec2{math::Clamp(center.x, half.x, screen.x - half.x),
                math::Clamp(center.y, half.y, screen.y - half.y)};
}

// 엄지 자리를 스틱 값으로 바꾼다. 원 안의 점을 정사각형으로 편다: 방향은 그대로이고, 대각선 끝이
// (1, 1)이 된다. 크기 0인 배경은 값이 0이다.
Vec2 VirtualJoystickValue(Vec2 thumb, Vec2 visualSize) noexcept {
    if (visualSize.x <= 0.0f || visualSize.y <= 0.0f) {
        return Vec2{};
    }

    const Vec2 offset{thumb.x * 2.0f / visualSize.x, thumb.y * 2.0f / visualSize.y};
    const float lengthSquared = offset.x * offset.x + offset.y * offset.y;
    if (lengthSquared <= VirtualJoystickCenterTolerance) {
        return Vec2{};
    }

    const float longest = math::Max(math::Abs(offset.x), math::Abs(offset.y));
    return offset * (math::Sqrt(lengthSquared) / longest);
}

// 키 하나의 값을 out에 더한다. 축은 뒤에 온 값이 이기고, 버튼과 키는 하나라도 눌리면 눌림이다.
void VirtualJoystickApply(VirtualJoystickOutput& out, input::InputKey key, float value,
                          bool pressed) noexcept {
    switch (key.kind) {
    case input::InputKeyKind::GamepadAxis:
        if (key.code < input::GamepadAxisCount) {
            out.gamepad.connected = true;
            out.gamepad.axes[key.code] = value;
            out.virtualAxes |= uint32{1} << key.code;
        }

        break;
    case input::InputKeyKind::GamepadButton:
        if (key.code < input::GamepadButtonCount) {
            out.gamepad.connected = true;
            out.gamepad.buttons |= pressed ? uint32{1} << key.code : 0;
        }

        break;
    case input::InputKeyKind::Keyboard:
        if (key.code < input::KeyCount && pressed) {
            out.keys[key.code / VirtualJoystickOutput::KeyWordBits] |=
                uint64{1} << (key.code % VirtualJoystickOutput::KeyWordBits);
        }

        break;
    default:
        break;
    }
}

} // namespace

Result<void> VirtualJoystickState::SetControls(Span<const VirtualJoystickControl> controls,
                                               const VirtualJoystickSettings& settings) noexcept {
    Array<Entry> entries(entries_.GetAllocator());
    if (auto reserved = entries.TryReserve(controls.Size()); !reserved) {
        return reserved;
    }

    for (const VirtualJoystickControl& control : controls) {
        Entry entry;
        entry.control = control;
        Place(entry);
        (void)entries.TryPushBack(entry);
    }

    // 쓰던 것을 바꾸면 불투명도는 하던 대로 이어진다. 처음 넣을 때만 쉬는 값에서 시작한다.
    const bool first = entries_.IsEmpty();
    entries_ = Move(entries);
    settings_ = settings;
    if (settings.startupDelayMs > 0.0f) {
        phase_ = Phase::WaitingForStart;
        opacity_ = 0.0f;
    } else if (first) {
        phase_ = Phase::Inactive;
        opacity_ = settings.inactiveOpacity;
    }

    return Result<void>::Success();
}

void VirtualJoystickState::SetSize(Vec2 size) noexcept {
    const bool valid =
        math::IsFinite(size.x) && math::IsFinite(size.y) && size.x > 0.0f && size.y > 0.0f;
    const Vec2 next = valid ? size : Vec2{};
    if (next == size_) {
        return;
    }

    size_ = next;
    for (Entry& entry : entries_) {
        const Vec2 before = entry.visualSize;
        const Vec2 offset = entry.touch - entry.visualCenter;
        Place(entry);
        // 잡혀 있는 엄지를 새 배경에 비례해 옮겨 보내는 값을 유지한다.
        const Vec2 ratio{before.x > 0.0f ? entry.visualSize.x / before.x : 0.0f,
                         before.y > 0.0f ? entry.visualSize.y / before.y : 0.0f};
        entry.thumb = entry.thumb * ratio;
        // 눌러서 옮긴 중심도 손가락에 맞춰 둔다. 제자리로 돌리면 다음 이동에 값이 튄다.
        if (entry.engaged && !settings_.preventRecenter) {
            entry.visualCenter = entry.touch - offset * ratio;
        }
    }
}

void VirtualJoystickState::Place(Entry& entry) const noexcept {
    const float scale = math::Max(size_.x, size_.y) / VirtualJoystickReferenceSize;
    entry.center = VirtualJoystickResolve(entry.control.center, size_, scale);
    entry.visualSize = VirtualJoystickResolve(entry.control.visualSize, size_, scale);
    entry.thumbSize = VirtualJoystickResolve(entry.control.thumbSize, size_, scale);
    entry.interactionSize = VirtualJoystickResolve(entry.control.interactionSize, size_, scale);
    entry.visualCenter = entry.center;
}

bool VirtualJoystickState::TouchBegan(uint32 finger, Vec2 position) noexcept {
    if (finger >= NoFinger) {
        return false;
    }

    for (Entry& entry : entries_) {
        // 이미 잡고 있는 손가락의 시작은 이동으로 본다(InputState와 같다).
        if (entry.finger == finger) {
            return TouchMoved(finger, position);
        }
    }

    for (Entry& entry : entries_) {
        if (entry.finger != NoFinger ||
            !VirtualJoystickContains(entry.center, entry.interactionSize, position)) {
            continue;
        }

        entry.finger = finger;
        entry.waitedSeconds = 0.0f;
        entry.pendingCenter = position;
        if (settings_.activationDelayMs > 0.0f) {
            return false;
        }

        Engage(entry, position);
        return true;
    }

    return false;
}

void VirtualJoystickState::Engage(Entry& entry, Vec2 position) noexcept {
    const Vec2 aligned = VirtualJoystickAlign(position, entry.visualSize, size_);
    entry.touch = position;
    entry.engaged = true;
    entry.pulse = true;
    // 단계도 바로 바꾼다. 프레임 끝에 바꾸면 첫 프레임에 쉬는 값 쪽으로 한 번 내려간다.
    phase_ = Phase::Active;
    opacity_ = settings_.activeOpacity;
    if (!settings_.preventRecenter) {
        entry.visualCenter = aligned;
    }

    MoveThumb(entry, aligned);
}

void VirtualJoystickState::MoveThumb(Entry& entry, Vec2 position) const noexcept {
    entry.thumb = Vec2{};
    if (entry.visualSize.x > 0.0f && entry.visualSize.y > 0.0f) {
        // 배경 크기의 타원 밖이면 그 방향의 타원 위로 당긴다.
        const Vec2 offset = position - entry.visualCenter;
        const float x = offset.x * 2.0f / entry.visualSize.x;
        const float y = offset.y * 2.0f / entry.visualSize.y;
        const float lengthSquared = x * x + y * y;
        entry.thumb = lengthSquared > 1.0f ? offset * math::InvSqrt(lengthSquared) : offset;
    }

    entry.thumb = VirtualJoystickAlign(entry.visualCenter + entry.thumb, entry.thumbSize, size_) -
                  entry.visualCenter;
}

bool VirtualJoystickState::TouchMoved(uint32 finger, Vec2 position) noexcept {
    for (Entry& entry : entries_) {
        if (finger >= NoFinger || entry.finger != finger) {
            continue;
        }

        if (entry.engaged && math::IsFinite(position.x) && math::IsFinite(position.y)) {
            entry.touch = position;
            MoveThumb(entry, position);
        }

        return entry.engaged;
    }

    return false;
}

bool VirtualJoystickState::Release(uint32 finger, bool cancelled) noexcept {
    for (Entry& entry : entries_) {
        if (finger >= NoFinger || entry.finger != finger) {
            continue;
        }

        const bool engaged = entry.engaged;
        entry.finger = NoFinger;
        entry.engaged = false;
        entry.pulse = entry.pulse && !cancelled;
        entry.lifted =
            entry.lifted || (engaged && entry.control.treatAsButton && !IsHeldElsewhere(entry));
        entry.thumb = Vec2{};
        return engaged;
    }

    return false;
}

bool VirtualJoystickState::IsHeldElsewhere(const Entry& released) const noexcept {
    for (const Entry& entry : entries_) {
        if (&entry != &released && entry.engaged && entry.control.treatAsButton &&
            entry.control.mainKey == released.control.mainKey) {
            return true;
        }
    }

    return false;
}

bool VirtualJoystickState::TouchEnded(uint32 finger) noexcept {
    return Release(finger, false);
}

bool VirtualJoystickState::TouchCancelled(uint32 finger) noexcept {
    return Release(finger, true);
}

void VirtualJoystickState::ReleaseAll() noexcept {
    for (Entry& entry : entries_) {
        entry.lifted = entry.lifted || (entry.engaged && entry.control.treatAsButton);
        entry.finger = NoFinger;
        entry.engaged = false;
        entry.pulse = false;
        entry.thumb = Vec2{};
    }
}

bool VirtualJoystickState::IsHolding(uint32 finger) const noexcept {
    for (const Entry& entry : entries_) {
        if (finger < NoFinger && entry.finger == finger) {
            return true;
        }
    }

    return false;
}

float VirtualJoystickState::TargetOpacity() const noexcept {
    return phase_ == Phase::Active || phase_ == Phase::CountingDownToInactive
               ? settings_.activeOpacity
               : settings_.inactiveOpacity;
}

void VirtualJoystickState::SnapOpacity() noexcept {
    const bool starting = phase_ == Phase::WaitingForStart || phase_ == Phase::CountingDownToStart;
    opacity_ = starting ? 0.0f : TargetOpacity();
}

void VirtualJoystickState::Advance(float seconds) noexcept {
    const float elapsed = math::IsFinite(seconds) && seconds > 0.0f ? seconds : 0.0f;
    if (phase_ == Phase::WaitingForStart || phase_ == Phase::CountingDownToStart) {
        opacity_ = 0.0f;
    } else {
        opacity_ = math::Lerp(opacity_, TargetOpacity(),
                              math::Min(1.0f, VirtualJoystickOpacityRate * elapsed));
    }

    bool held = false;
    for (Entry& entry : entries_) {
        if (entry.finger == NoFinger) {
            continue;
        }

        held = true;
        if (!entry.engaged) {
            entry.waitedSeconds += elapsed;
            if (entry.waitedSeconds > VirtualJoystickSeconds(settings_.activationDelayMs)) {
                Engage(entry, entry.pendingCenter);
            }
        }
    }

    AdvancePhase(held, elapsed);
}

void VirtualJoystickState::AdvancePhase(bool held, float seconds) noexcept {
    // 하나라도 잡혀 있으면 바로 조작 중이다.
    if (held || settings_.preventRecenter) {
        phase_ = Phase::Active;
        return;
    }

    switch (phase_) {
    case Phase::WaitingForStart:
        phase_ = Phase::CountingDownToStart;
        countdownSeconds_ = VirtualJoystickSeconds(settings_.startupDelayMs);
        break;
    case Phase::CountingDownToStart:
        countdownSeconds_ -= seconds;
        if (countdownSeconds_ <= 0.0f) {
            phase_ = Phase::Inactive;
        }

        break;
    case Phase::Active:
        phase_ = Phase::CountingDownToInactive;
        countdownSeconds_ = VirtualJoystickSeconds(settings_.timeUntilDeactiveMs);
        break;
    case Phase::CountingDownToInactive:
        countdownSeconds_ -= seconds;
        if (countdownSeconds_ <= 0.0f) {
            const bool resets = settings_.timeUntilResetMs > 0.0f;
            phase_ = resets ? Phase::CountingDownToReset : Phase::Inactive;
            countdownSeconds_ = VirtualJoystickSeconds(settings_.timeUntilResetMs);
        }

        break;
    case Phase::CountingDownToReset:
        countdownSeconds_ -= seconds;
        if (countdownSeconds_ <= 0.0f) {
            for (Entry& entry : entries_) {
                entry.visualCenter = entry.center;
            }

            phase_ = Phase::Inactive;
        }

        break;
    case Phase::Inactive:
        break;
    }
}

VirtualJoystickOutput VirtualJoystickState::TakeOutput() noexcept {
    VirtualJoystickOutput out;
    VirtualJoystickOutput lifted;
    for (Entry& entry : entries_) {
        if (entry.lifted) {
            entry.lifted = false;
            VirtualJoystickApply(lifted, entry.control.mainKey, 0.0f, true);
        }

        const bool pulse = entry.pulse;
        entry.pulse = false;
        const VirtualJoystickControl& control = entry.control;
        if (control.treatAsButton) {
            if (entry.engaged || pulse) {
                VirtualJoystickApply(out, control.mainKey, control.inputScale.x, true);
                // 이미 뗀 버튼은 이번에 눌림만 보냈다. 다음에 바로 눌리면 그 사이의 놓음을 알린다.
                entry.lifted = !entry.engaged && !IsHeldElsewhere(entry);
            }

            continue;
        }

        if (!entry.engaged) {
            continue;
        }

        // 화면은 아래가 +이고 스틱은 위가 +다.
        const Vec2 value = VirtualJoystickValue(entry.thumb, entry.visualSize);
        const float x = value.x * control.inputScale.x;
        const float y = -value.y * control.inputScale.y;
        VirtualJoystickApply(out, control.mainKey, x, x != 0.0f);
        VirtualJoystickApply(out, control.altKey, y, y != 0.0f);
    }

    // 지난번에 보낸 눌림이 끊겼다가 이어질 때만 다시 눌림이다.
    out.repressedButtons = lifted.gamepad.buttons & out.gamepad.buttons & sentButtons_;
    sentButtons_ = out.gamepad.buttons;
    for (uint32 word = 0; word < VirtualJoystickOutput::KeyWords; ++word) {
        out.repressedKeys[word] = lifted.keys[word] & out.keys[word] & sentKeys_[word];
        sentKeys_[word] = out.keys[word];
    }

    return out;
}

VirtualJoystickShape VirtualJoystickState::Shape(usize control) const noexcept {
    VirtualJoystickShape shape;
    if (control < entries_.Size()) {
        const Entry& entry = entries_[control];
        shape.backgroundCenter = entry.visualCenter;
        shape.backgroundSize = entry.visualSize;
        shape.thumbCenter = entry.visualCenter + entry.thumb;
        shape.thumbSize = entry.thumbSize;
        shape.touchCenter = entry.center;
        shape.touchSize = entry.interactionSize;
        shape.held = entry.engaged;
    }

    return shape;
}

} // namespace rocks::ui
