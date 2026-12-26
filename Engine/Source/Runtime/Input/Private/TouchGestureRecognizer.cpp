#include <Core/Math/MathUtility.h>
#include <Input/TouchGestureRecognizer.h>

namespace rocks::input {

namespace {

constexpr float FullTurnDegrees = 360.0f;
constexpr float HalfTurnDegrees = 180.0f;

// UE FRotator::ClampAxis와 같이 [0, 360)으로 접는다.
float ClampAxis(float degrees) noexcept {
    float angle = math::Fmod(degrees, FullTurnDegrees);
    if (angle < 0.0f) {
        angle += FullTurnDegrees;
    }

    return angle;
}

// 두 각도의 차이를 (-180, 180]으로 접는다(가까운 쪽으로 돈 각).
float AngleDelta(float to, float from) noexcept {
    const float delta = ClampAxis(to - from);
    return delta > HalfTurnDegrees ? delta - FullTurnDegrees : delta;
}

float DistanceSquared(float ax, float ay, float bx, float by) noexcept {
    const float dx = ax - bx;
    const float dy = ay - by;
    return dx * dx + dy * dy;
}

constexpr uint32 Index(TouchGesture gesture) noexcept {
    return static_cast<uint32>(gesture);
}

// 닿아 있는 손가락 가운데 except가 아닌 가장 작은 번호다. 없으면 MaxTouches다.
uint32 FirstDownFinger(const InputState& state, uint32 except) noexcept {
    for (uint32 finger = 0; finger < MaxTouches; ++finger) {
        if (finger != except && state.IsTouchDown(finger)) {
            return finger;
        }
    }

    return MaxTouches;
}

// 지난 프레임부터 떼지 않고 닿아 있는 손가락인지다(한 프레임 안에 떼고 다시 닿으면 거짓).
bool IsHeld(const InputState& state, uint32 finger) noexcept {
    return state.IsTouchDown(finger) && !state.WasTouchBegan(finger);
}

} // namespace

void TouchGestureRecognizer::Update(const InputState& state, float deltaSeconds,
                                    float distanceScale) noexcept {
    // 지난 프레임의 시작·끝 표지를 지운다(값은 진행 중인 제스처만 남긴다).
    for (TouchGestureValue& gesture : values_) {
        gesture.started = false;
        gesture.ended = false;
        if (!gesture.active) {
            gesture.value = 0.0f;
        }
    }

    const uint32 count = state.TouchCount();
    const float scale = distanceScale > 0.0f ? distanceScale * distanceScale : 1.0f;
    if (count >= 2) {
        UpdatePair(state, scale);
    } else if (values_[Index(TouchGesture::Pinch)].active) {
        EndPair();
    }

    UpdateFlick(state, count, deltaSeconds, scale);
    previousCount_ = count;
}

bool TouchGestureRecognizer::SelectPair(const InputState& state) noexcept {
    bool changed = false;
    for (uint32 slot = 0; slot < 2; ++slot) {
        if (!IsHeld(state, pair_[slot])) {
            pair_[slot] = FirstDownFinger(state, pair_[1 - slot]);
            changed = true;
        }
    }

    return changed;
}

void TouchGestureRecognizer::UpdatePair(const InputState& state, float thresholdScale) noexcept {
    const bool changed = SelectPair(state);
    const float startX = state.TouchX(pair_[0]);
    const float startY = state.TouchY(pair_[0]);
    const float endX = state.TouchX(pair_[1]);
    const float endY = state.TouchY(pair_[1]);
    const float distanceSquared = DistanceSquared(startX, startY, endX, endY);
    const float angle =
        ClampAxis(math::RadiansToDegrees(math::Atan2(startY - endY, startX - endX)));
    TouchGestureValue& pinch = values_[Index(TouchGesture::Pinch)];
    TouchGestureValue& rotate = values_[Index(TouchGesture::Rotate)];
    if (!pinch.active) {
        // 직전 pinch 점에 가까우면 이전 기준 거리를 이어 쓰고, 아니면 새로 잡는다.
        const float threshold = PinchReanchorDistanceSquared * thresholdScale;
        if (anchorDistanceSquared_ == 0.0f ||
            DistanceSquared(lastPinchStartX_, lastPinchStartY_, startX, startY) > threshold ||
            DistanceSquared(lastPinchEndX_, lastPinchEndY_, endX, endY) > threshold) {
            anchorDistanceSquared_ = distanceSquared;
        }

        pinch.started = true;
        pinch.active = true;
        rotate.started = true;
        rotate.active = true;
        rotate.value = 0.0f;
        lastAngle_ = angle;
    } else if (changed) {
        // 손가락이 바뀌었다: 지금 값이 그대로 나오도록 기준 거리와 직전 각도를 맞춘다.
        anchorDistanceSquared_ =
            pinch.value > 0.0f ? distanceSquared / pinch.value : distanceSquared;
        lastAngle_ = angle;
    }

    pinch.value = anchorDistanceSquared_ > 0.0f ? distanceSquared / anchorDistanceSquared_ : 1.0f;
    rotate.value += AngleDelta(angle, lastAngle_);
    lastAngle_ = angle;
    lastPinchStartX_ = startX;
    lastPinchStartY_ = startY;
    lastPinchEndX_ = endX;
    lastPinchEndY_ = endY;
}

void TouchGestureRecognizer::EndPair() noexcept {
    // 값은 마지막 값을 이 프레임까지 유지한다.
    const TouchGesture twoFinger[] = {TouchGesture::Pinch, TouchGesture::Rotate};
    for (TouchGesture gesture : twoFinger) {
        values_[Index(gesture)].active = false;
        values_[Index(gesture)].ended = true;
    }

    pair_[0] = NoFinger;
    pair_[1] = NoFinger;
}

void TouchGestureRecognizer::UpdateFlick(const InputState& state, uint32 count, float deltaSeconds,
                                         float thresholdScale) noexcept {
    if (count >= 2) {
        // 둘째 손가락이 닿으면 모두 뗄 때까지 Flick이 없다.
        flickFinger_ = NoFinger;
        return;
    }

    if (count == 1) {
        const uint32 finger = FirstDownFinger(state, NoFinger);
        if (finger == flickFinger_ && IsHeld(state, finger)) {
            flickX_ = state.TouchX(finger);
            flickY_ = state.TouchY(finger);
            flickSeconds_ += deltaSeconds;
        } else if (previousCount_ == 0 || flickFinger_ != NoFinger) {
            // 첫 손가락이 닿았거나, 한 프레임에 떼고 다시 닿았다: 새로 시작한다.
            flickFinger_ = finger;
            flickStartX_ = state.TouchX(finger);
            flickStartY_ = state.TouchY(finger);
            flickX_ = flickStartX_;
            flickY_ = flickStartY_;
            flickSeconds_ = 0.0f;
        }

        return;
    }

    if (flickFinger_ == NoFinger) {
        return;
    }

    if (!state.WasTouchCancelled(flickFinger_) && flickSeconds_ < FlickMaxSeconds &&
        DistanceSquared(flickX_, flickY_, flickStartX_, flickStartY_) >
            FlickMinDistanceSquared * thresholdScale) {
        // 화면 +X 기준 각이다(오른쪽 0, 위 90, 왼쪽 180, 아래 270 — 화면 Y는 아래가 +).
        TouchGestureValue& flick = values_[Index(TouchGesture::Flick)];
        flick.started = true;
        flick.ended = true;
        flick.value = ClampAxis(
            math::RadiansToDegrees(math::Atan2(-(flickY_ - flickStartY_), flickX_ - flickStartX_)));
    }

    flickFinger_ = NoFinger;
}

const TouchGestureValue& TouchGestureRecognizer::Gesture(TouchGesture gesture) const noexcept {
    const uint32 index = Index(gesture) < TouchGestureCount ? Index(gesture) : 0u;
    return values_[index];
}

void TouchGestureRecognizer::Reset() noexcept {
    *this = TouchGestureRecognizer();
}

} // namespace rocks::input
