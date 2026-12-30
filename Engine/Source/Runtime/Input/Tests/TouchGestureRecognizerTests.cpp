#include <Input/InputState.h>
#include <Input/TouchGestureRecognizer.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace touch_gesture_tests_file {

using namespace rocks::input;

namespace {

// 고정 프레임 시간이다(결정적 판정 — Flick의 시간 합만 이 값에 기댄다).
constexpr float FrameSeconds = 0.05f;

bool Near(float actual, float expected) noexcept {
    const float difference = actual - expected;
    return difference < 1.0e-3f && difference > -1.0e-3f;
}

struct Rig {
    InputState state;
    TouchGestureRecognizer recognizer;
    float distanceScale = 1.0f;

    template <usize Count>
    void Frame(const InputEvent (&events)[Count], float seconds = FrameSeconds) noexcept {
        state.BeginFrame(Span<const InputEvent>(events, Count));
        recognizer.Update(state, seconds, distanceScale);
    }

    void Frame(float seconds = FrameSeconds) noexcept {
        state.BeginFrame({});
        recognizer.Update(state, seconds, distanceScale);
    }

    const TouchGestureValue& Of(TouchGesture gesture) const noexcept {
        return recognizer.Gesture(gesture);
    }
};

} // namespace

// 두 손가락: pinch는 거리 제곱 비율, rotate는 시작한 뒤 돌린 각이다.
TEST(TouchGesture_PinchAndRotate) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f), InputEvent::TouchBegan(1, 100.0f, 0.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).started && rig.Of(TouchGesture::Pinch).active);
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 1.0f));
    CHECK(rig.Of(TouchGesture::Rotate).started && Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    rig.Frame({InputEvent::TouchMoved(1, 200.0f, 0.0f)});
    CHECK(!rig.Of(TouchGesture::Pinch).started && rig.Of(TouchGesture::Pinch).active);
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 4.0f));
    CHECK(Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    // 손가락 1이 아래로(화면 Y+) 가면 두 점 벡터(0−1)의 각이 180°에서 270°로 바뀐다.
    rig.Frame({InputEvent::TouchMoved(1, 0.0f, 100.0f)});
    CHECK(Near(rig.Of(TouchGesture::Rotate).value, 90.0f) &&
          Near(rig.Of(TouchGesture::Pinch).value, 1.0f));
    rig.Frame({InputEvent::TouchEnded(1, 0.0f, 100.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).ended && !rig.Of(TouchGesture::Pinch).active);
    CHECK(rig.Of(TouchGesture::Rotate).ended && !rig.Of(TouchGesture::Rotate).active);
    rig.Frame();
    CHECK(!rig.Of(TouchGesture::Pinch).ended && !rig.Of(TouchGesture::Rotate).ended);
}

// 직전 pinch 점 근처에서 다시 시작하면 이전 기준 거리를 이어 쓰고, 멀리서 시작하면 새로 잡는다.
TEST(TouchGesture_PinchReanchor) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f), InputEvent::TouchBegan(1, 0.0f, 100.0f)});
    rig.Frame({InputEvent::TouchEnded(0, 0.0f, 0.0f), InputEvent::TouchEnded(1, 0.0f, 100.0f)});
    rig.Frame();
    // 끝점이 직전 점에서 100 px(거리 제곱 10000 — 임계와 같아 넘지 않음) 떨어졌다: 기준 10000을
    // 잇는다.
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f), InputEvent::TouchBegan(1, 0.0f, 200.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).started && Near(rig.Of(TouchGesture::Pinch).value, 4.0f));
    rig.Frame({InputEvent::TouchEnded(0, 0.0f, 0.0f), InputEvent::TouchEnded(1, 0.0f, 200.0f)});
    rig.Frame();
    rig.Frame(
        {InputEvent::TouchBegan(0, 500.0f, 500.0f), InputEvent::TouchBegan(1, 600.0f, 500.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).started && Near(rig.Of(TouchGesture::Pinch).value, 1.0f));
}

// Flick: 0.25초 안에 100 px 넘게 움직이고 떼면 뗀 프레임에 한 번(시작·끝 함께), 값은 방향 각이다.
TEST(TouchGesture_FlickDirectionsAndLimits) {
    struct Case {
        float x;
        float y;
        float angle;
    };
    const Case directions[] = {{150.0f, 0.0f, 0.0f},
                               {0.0f, -150.0f, 90.0f},
                               {-150.0f, 0.0f, 180.0f},
                               {0.0f, 150.0f, 270.0f}};
    for (const Case& direction : directions) {
        Rig rig;
        rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
        rig.Frame({InputEvent::TouchMoved(0, direction.x, direction.y)});
        CHECK(!rig.Of(TouchGesture::Flick).started);
        rig.Frame({InputEvent::TouchEnded(0, direction.x, direction.y)});
        CHECK(rig.Of(TouchGesture::Flick).started && rig.Of(TouchGesture::Flick).ended);
        CHECK(!rig.Of(TouchGesture::Flick).active &&
              Near(rig.Of(TouchGesture::Flick).value, direction.angle));
        rig.Frame();
        CHECK(!rig.Of(TouchGesture::Flick).started);
    }

    // 느리다(머문 시간 합 0.25초 이상): 없음.
    Rig slow;
    slow.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    slow.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)}, 0.3f);
    slow.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f)});
    CHECK(!slow.Of(TouchGesture::Flick).started);
    // 짧다(100 px 이하): 없음.
    Rig small;
    small.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    small.Frame({InputEvent::TouchMoved(0, 90.0f, 0.0f)});
    small.Frame({InputEvent::TouchEnded(0, 90.0f, 0.0f)});
    CHECK(!small.Of(TouchGesture::Flick).started);
    // DPI 배율 2면 임계가 200 px다(TD14): 150 px는 없음.
    Rig dense;
    dense.distanceScale = 2.0f;
    dense.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    dense.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    dense.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f)});
    CHECK(!dense.Of(TouchGesture::Flick).started);
}

// TD22: UI가 0번을 가져 게임에 1번부터 와도 닿아 있는 두 손가락으로 판정한다. 뒤에 작은 번호가
// 닿아도 쓰던 손가락을 바꾸지 않는다.
TEST(TouchGesture_UsesTheFingersThatAreDown) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(1, 0.0f, 0.0f), InputEvent::TouchBegan(2, 100.0f, 0.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).started && Near(rig.Of(TouchGesture::Pinch).value, 1.0f));
    rig.Frame({InputEvent::TouchMoved(2, 200.0f, 0.0f)});
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 4.0f));
    rig.Frame({InputEvent::TouchBegan(0, 900.0f, 900.0f)});
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 4.0f) &&
          Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    rig.Frame({InputEvent::TouchMoved(2, 0.0f, 100.0f)});
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 1.0f) &&
          Near(rig.Of(TouchGesture::Rotate).value, 90.0f));
}

// TD22: 쓰던 손가락이 떨어져도 다른 손가락이 남아 있으면 제스처가 이어지고 값이 튀지 않는다.
TEST(TouchGesture_HandOverKeepsTheValues) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f), InputEvent::TouchBegan(1, 100.0f, 0.0f)});
    rig.Frame({InputEvent::TouchMoved(1, 200.0f, 0.0f)});
    rig.Frame({InputEvent::TouchBegan(2, 1000.0f, 0.0f)});
    rig.Frame({InputEvent::TouchEnded(0, 0.0f, 0.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).active && !rig.Of(TouchGesture::Pinch).ended);
    CHECK(!rig.Of(TouchGesture::Pinch).started);
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 4.0f) &&
          Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    // 새 두 손가락(2와 1)의 거리가 800에서 400으로 줄면 거리 제곱은 1/4이다.
    rig.Frame({InputEvent::TouchMoved(2, 600.0f, 0.0f)});
    CHECK(Near(rig.Of(TouchGesture::Pinch).value, 1.0f));
    // 한 프레임 안에 떼고 먼 곳에 다시 닿은 손가락도 새 손가락이다.
    rig.Frame({InputEvent::TouchEnded(2, 600.0f, 0.0f), InputEvent::TouchBegan(2, 200.0f, 50.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).active && Near(rig.Of(TouchGesture::Pinch).value, 1.0f) &&
          Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    rig.Frame({InputEvent::TouchEnded(1, 200.0f, 0.0f)});
    CHECK(rig.Of(TouchGesture::Pinch).ended && rig.Of(TouchGesture::Rotate).ended);
    CHECK(!rig.Of(TouchGesture::Pinch).active);
}

// TD23: 0도를 지나도 값이 튀지 않고, 한 바퀴를 넘으면 계속 쌓인다.
TEST(TouchGesture_RotateAccumulatesAcrossZero) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 100.0f, 0.0f), InputEvent::TouchBegan(1, 0.0f, 0.0f)});
    CHECK(Near(rig.Of(TouchGesture::Rotate).value, 0.0f));
    struct Step {
        float x;
        float y;
        float value;
    };
    const Step steps[] = {{0.0f, -100.0f, -90.0f},  {-100.0f, 0.0f, -180.0f},
                          {0.0f, 100.0f, -270.0f},  {100.0f, 0.0f, -360.0f},
                          {0.0f, -100.0f, -450.0f}, {100.0f, 0.0f, -360.0f}};
    for (const Step& step : steps) {
        rig.Frame({InputEvent::TouchMoved(0, step.x, step.y)});
        CHECK(Near(rig.Of(TouchGesture::Rotate).value, step.value));
    }
}

// TD24: Flick은 손가락 번호와 상관없고, 둘째 손가락이 닿았거나 취소된 터치는 Flick이 아니다.
TEST(TouchGesture_FlickNeedsOneUncancelledFinger) {
    Rig other;
    other.Frame({InputEvent::TouchBegan(3, 0.0f, 0.0f)});
    other.Frame({InputEvent::TouchMoved(3, 0.0f, -150.0f)});
    other.Frame({InputEvent::TouchEnded(3, 0.0f, -150.0f)});
    CHECK(other.Of(TouchGesture::Flick).started &&
          Near(other.Of(TouchGesture::Flick).value, 90.0f));

    // 둘째 손가락이 닿았다 떨어지면 남은 손가락이 빨리 움직여도 없다. 다 떼면 다시 된다.
    Rig two;
    two.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    two.Frame({InputEvent::TouchBegan(1, 50.0f, 0.0f)});
    two.Frame({InputEvent::TouchEnded(1, 50.0f, 0.0f)});
    two.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    two.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f)});
    CHECK(!two.Of(TouchGesture::Flick).started);
    two.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    two.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    two.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f)});
    CHECK(two.Of(TouchGesture::Flick).started);

    // OS 취소와 포커스 상실.
    Rig cancelled;
    cancelled.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    cancelled.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    cancelled.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f, true)});
    CHECK(!cancelled.Of(TouchGesture::Flick).started);
    cancelled.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    cancelled.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    cancelled.Frame({InputEvent::FocusLost()});
    CHECK(!cancelled.Of(TouchGesture::Flick).started);
}

// TD24: 앞 제스처와 먼 곳을 짧게 탭해도 앞 위치가 남아 Flick이 되지 않는다. 한 프레임 안에 떼고
// 다시 닿은 손가락은 새 시작 위치에서 잰다.
TEST(TouchGesture_FlickStartsFromItsOwnPosition) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    rig.Frame({InputEvent::TouchMoved(0, 150.0f, 0.0f)});
    rig.Frame({InputEvent::TouchEnded(0, 150.0f, 0.0f)});
    CHECK(rig.Of(TouchGesture::Flick).started);
    rig.Frame({InputEvent::TouchBegan(0, 1000.0f, 1000.0f)});
    rig.Frame({InputEvent::TouchEnded(0, 1000.0f, 1000.0f)});
    CHECK(!rig.Of(TouchGesture::Flick).started);
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f)});
    rig.Frame({InputEvent::TouchEnded(0, 0.0f, 0.0f), InputEvent::TouchBegan(0, 500.0f, 0.0f)});
    rig.Frame();
    rig.Frame({InputEvent::TouchEnded(0, 500.0f, 0.0f)});
    CHECK(!rig.Of(TouchGesture::Flick).started);
}

// Reset은 진행 중인 제스처를 지운다.
TEST(TouchGesture_Reset) {
    Rig rig;
    rig.Frame({InputEvent::TouchBegan(0, 0.0f, 0.0f), InputEvent::TouchBegan(1, 100.0f, 0.0f)});
    rig.recognizer.Reset();
    CHECK(!rig.Of(TouchGesture::Pinch).active && !rig.Of(TouchGesture::Rotate).active);
}

} // namespace touch_gesture_tests_file
