#pragma once

#include <Input/InputState.h>

namespace rocks::input {

// 터치 제스처 종류다(UE EKeys::Gesture_Pinch·Gesture_Rotate·Gesture_Flick —
// Docs/Design/TouchInput.ko.md 5.1절). Tap·LongPress·Pan은 인식기가 만들지 않는다(매핑 trigger로
// 만든다 — TD8).
enum class TouchGesture : uint8 {
    Pinch,
    Rotate,
    Flick,
    Count
};

inline constexpr uint32 TouchGestureCount = static_cast<uint32>(TouchGesture::Count);

// 제스처 하나의 이번 프레임 상태다.
// - Pinch: 손가락 둘이 닿아 있는 동안 active, 값은 기준 거리 제곱 대비 현재 거리 제곱
// 비율(시작 1.0).
// - Rotate: 같은 동안 active, 값은 시작한 뒤 돌린 각의 합(도, 화면에서 시계 방향이 +)이다. 한
// 바퀴를 넘으면 360보다 커진다. 시작 프레임 값은 0이다.
// - Flick: 뗀 프레임에만 started·ended가 함께 참이고, 값은 이동 방향 각(도, 오른쪽 0·위 90 —
//   [0, 360)).
struct TouchGestureValue {
    bool started = false;
    bool active = false;
    bool ended = false;
    float value = 0.0f;
};

// 터치 상태에서 Pinch·Rotate·Flick을 인식한다. 판정 수치는 UE FGestureRecognizer와 같다
// (Engine/Private/GestureRecognizer.cpp). 거리 임계는 픽셀 단위이며 distanceScale(DPI 배율, 기본 1
// — TD14)을 곱한다. UE와 다른 점(5.1절):
// - 손가락 번호 0·1이 아니라 닿아 있는 두 손가락을 쓴다. UI가 0번을 가지면 게임에는 1번부터 온다.
// - 쓰던 손가락이 떨어지고 다른 손가락이 남아 있으면 그 손가락으로 이어 가고 값은 튀지 않는다.
// - Flick은 손가락 하나로 시작해 취소 없이 끝난 터치만이다.
//
// 사용 예(PlayerController가 입력 스냅숏 다음에 부른다):
//   recognizer.Update(playerInput, deltaSeconds);
//   const TouchGestureValue& pinch = recognizer.Gesture(TouchGesture::Pinch);
//   if (pinch.active) { Zoom(pinch.value); }
//
// 스레드: 동기화하지 않는다. 게임 스레드에서 프레임마다 한 번 부른다(시간에 기대는 판정은 Flick의
// deltaSeconds 합뿐이며, 고정 delta면 결정적이다).
class ROCKS_INPUT_API TouchGestureRecognizer {
public:
    // Pinch 기준 거리를 다시 잡는 임계(거리 제곱, px²)다. 두 점이 직전 pinch 점에서 이만큼 넘게
    // 벗어나면 새 pinch로 본다(UE PinchThreshold 10000 — 100 px).
    static constexpr float PinchReanchorDistanceSquared = 10000.0f;
    // Flick: 이 시간(초) 안에 떼고, 이동 거리 제곱이 FlickMinDistanceSquared(px²)를 넘어야 한다(UE
    // 0.25 s·10000).
    static constexpr float FlickMaxSeconds = 0.25f;
    static constexpr float FlickMinDistanceSquared = 10000.0f;

    // 한 프레임을 처리한다. deltaSeconds는 이번 프레임 시간, distanceScale은 거리 임계 배율이다.
    void Update(const InputState& state, float deltaSeconds, float distanceScale = 1.0f) noexcept;

    const TouchGestureValue& Gesture(TouchGesture gesture) const noexcept;

    // 진행 중인 제스처와 기억을 모두 지운다(손가락 상태가 끊길 때 — 입력 원천 교체 등).
    void Reset() noexcept;

private:
    // 쓰는 손가락이 없다는 표시다(어떤 손가락 번호도 아니다).
    static constexpr uint32 NoFinger = MaxTouches;

    // 두 손가락 제스처가 쓰는 손가락을 고른다. 바뀐 손가락이 있으면 참이다.
    bool SelectPair(const InputState& state) noexcept;
    void UpdatePair(const InputState& state, float thresholdScale) noexcept;
    void EndPair() noexcept;
    void UpdateFlick(const InputState& state, uint32 count, float deltaSeconds,
                     float thresholdScale) noexcept;

    TouchGestureValue values_[TouchGestureCount];
    // Pinch·Rotate가 쓰는 두 손가락이다(없으면 NoFinger).
    uint32 pair_[2] = {NoFinger, NoFinger};
    float anchorDistanceSquared_ = 0.0f;
    float lastPinchStartX_ = 0.0f;
    float lastPinchStartY_ = 0.0f;
    float lastPinchEndX_ = 0.0f;
    float lastPinchEndY_ = 0.0f;
    float lastAngle_ = 0.0f;
    // Flick이 될 수 있는 손가락과 그 시작·마지막 위치다.
    uint32 flickFinger_ = NoFinger;
    float flickStartX_ = 0.0f;
    float flickStartY_ = 0.0f;
    float flickX_ = 0.0f;
    float flickY_ = 0.0f;
    float flickSeconds_ = 0.0f;
    uint32 previousCount_ = 0;
};

} // namespace rocks::input
