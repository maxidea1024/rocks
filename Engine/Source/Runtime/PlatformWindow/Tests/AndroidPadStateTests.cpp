#include "../Private/Common/AndroidPadState.h"

#include "../Private/Common/AndroidInputCodes.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace android_pad_state_tests_file {

using input::GamepadAxis;
using input::GamepadButton;
using input::GamepadSnapshot;
using platform::android::AndroidPadState;
using platform::android::PadAxes;
namespace android = platform::android;

constexpr uint32 Bit(GamepadButton button) {
    return 1u << static_cast<uint32>(button);
}

float Axis(const GamepadSnapshot& snapshot, GamepadAxis axis) {
    return snapshot.axes[static_cast<uint32>(axis)];
}

struct PadKey {
    int32 code;
    GamepadButton button;
};

// UE AndroidGameControllerMapper의 표준 배치다(TouchInput 4.2절).
const PadKey PadKeys[] = {
    {android::KeyCodeButtonA, GamepadButton::South},
    {android::KeyCodeDpadCenter, GamepadButton::South},
    {android::KeyCodeButtonB, GamepadButton::East},
    {android::KeyCodeButtonX, GamepadButton::West},
    {android::KeyCodeButtonY, GamepadButton::North},
    {android::KeyCodeButtonL1, GamepadButton::LeftShoulder},
    {android::KeyCodeButtonR1, GamepadButton::RightShoulder},
    {android::KeyCodeButtonSelect, GamepadButton::Back},
    {android::KeyCodeBack, GamepadButton::Back},
    {android::KeyCodeButtonStart, GamepadButton::Start},
    {android::KeyCodeMenu, GamepadButton::Start},
    {android::KeyCodeButtonThumbLeft, GamepadButton::LeftThumb},
    {android::KeyCodeButtonThumbRight, GamepadButton::RightThumb},
    {android::KeyCodeDpadUp, GamepadButton::DPadUp},
    {android::KeyCodeDpadDown, GamepadButton::DPadDown},
    {android::KeyCodeDpadLeft, GamepadButton::DPadLeft},
    {android::KeyCodeDpadRight, GamepadButton::DPadRight},
};

TEST(AndroidPadState_KeysPressTheirButton) {
    uint32 covered = 0;
    for (const PadKey& entry : PadKeys) {
        AndroidPadState pad;
        pad.Connect(true);
        CHECK(AndroidPadState::IsPadKey(entry.code));
        pad.SetKey(entry.code, true);
        CHECK(pad.Snapshot().buttons == Bit(entry.button));
        pad.SetKey(entry.code, false);
        CHECK(pad.Snapshot().buttons == 0);
        covered |= Bit(entry.button);
    }

    // 모든 패드 버튼에 키코드가 있다.
    CHECK(covered == (1u << input::GamepadButtonCount) - 1u);
}

// 패드가 받지 않는 키코드는 아무것도 바꾸지 않는다.
TEST(AndroidPadState_OtherKeysAreNotPadKeys) {
    const int32 codes[] = {
        0,
        -1,
        android::KeyCodeVolumeUp,
        android::KeyCodeA,
        android::KeyCodeButtonC,
        android::KeyCodeButtonZ,
        android::KeyCodeButtonMode,
    };
    AndroidPadState pad;
    pad.Connect(false);
    for (const int32 code : codes) {
        CHECK(!AndroidPadState::IsPadKey(code));
        pad.SetKey(code, true);
        CHECK(pad.Snapshot().buttons == 0);
        GamepadSnapshot pressed;
        CHECK(!pad.PendingPress(pressed));
    }
}

// 스틱의 Y는 위가 +가 되게 뒤집고, 트리거는 두 축 가운데 큰 값이다.
TEST(AndroidPadState_AxesFollowTheRocksDirections) {
    AndroidPadState pad;
    pad.Connect(true);
    PadAxes axes;
    axes.x = 0.1f;
    axes.y = 0.2f;
    axes.z = -0.3f;
    axes.rz = -0.4f;
    axes.leftTrigger = 0.5f;
    axes.brake = 0.6f;
    axes.rightTrigger = 0.8f;
    axes.gas = 0.7f;
    pad.SetAxes(axes);
    const GamepadSnapshot snapshot = pad.Snapshot();
    CHECK(Axis(snapshot, GamepadAxis::LeftX) == 0.1f);
    CHECK(Axis(snapshot, GamepadAxis::LeftY) == -0.2f);
    CHECK(Axis(snapshot, GamepadAxis::RightX) == -0.3f);
    CHECK(Axis(snapshot, GamepadAxis::RightY) == 0.4f);
    CHECK(Axis(snapshot, GamepadAxis::LeftTrigger) == 0.6f);
    CHECK(Axis(snapshot, GamepadAxis::RightTrigger) == 0.8f);
    CHECK(snapshot.buttons == 0);
}

// HAT은 0.5를 넘어야 방향이다. 0.5 자신은 아니다.
TEST(AndroidPadState_HatPressesDirections) {
    struct Case {
        float x;
        float y;
        uint32 buttons;
    };

    const Case cases[] = {
        {0.0f, 0.0f, 0},
        {0.5f, -0.5f, 0},
        {-1.0f, 0.0f, Bit(GamepadButton::DPadLeft)},
        {1.0f, 0.0f, Bit(GamepadButton::DPadRight)},
        {0.0f, -1.0f, Bit(GamepadButton::DPadUp)},
        {0.0f, 1.0f, Bit(GamepadButton::DPadDown)},
        {1.0f, 1.0f, Bit(GamepadButton::DPadRight) | Bit(GamepadButton::DPadDown)},
    };
    for (const Case& entry : cases) {
        AndroidPadState pad;
        pad.Connect(true);
        PadAxes axes;
        axes.hatX = entry.x;
        axes.hatY = entry.y;
        pad.SetAxes(axes);
        CHECK(pad.Snapshot().buttons == entry.buttons);
        pad.SetAxes(PadAxes{});
        CHECK(pad.Snapshot().buttons == 0);
    }
}

// 방향을 키로 보내는 패드다. 스틱을 움직이는 축 이벤트(HAT 0)가 누른 방향을 풀지 않는다.
TEST(AndroidPadState_StickMovesKeepKeyDirections) {
    AndroidPadState pad;
    pad.Connect(true);
    pad.SetKey(android::KeyCodeDpadLeft, true);
    PadAxes axes;
    axes.x = 1.0f;
    pad.SetAxes(axes);
    CHECK(pad.Snapshot().buttons == Bit(GamepadButton::DPadLeft));

    // HAT과 키가 같은 방향을 누르면 둘 다 떼야 풀린다.
    axes.hatX = -1.0f;
    pad.SetAxes(axes);
    pad.SetKey(android::KeyCodeDpadLeft, false);
    CHECK(pad.Snapshot().buttons == Bit(GamepadButton::DPadLeft));
    pad.SetAxes(PadAxes{});
    CHECK(pad.Snapshot().buttons == 0);
}

// 트리거 축이 없는 장치만 L2·R2 키를 축 1로 본다.
TEST(AndroidPadState_TriggerKeysOnlyWithoutTriggerAxes) {
    AndroidPadState digital;
    digital.Connect(false);
    CHECK(AndroidPadState::IsPadKey(android::KeyCodeButtonL2));
    CHECK(AndroidPadState::IsPadKey(android::KeyCodeButtonR2));
    digital.SetKey(android::KeyCodeButtonL2, true);
    CHECK(Axis(digital.Snapshot(), GamepadAxis::LeftTrigger) == 1.0f);
    CHECK(Axis(digital.Snapshot(), GamepadAxis::RightTrigger) == 0.0f);
    // 스틱의 축 이벤트가 와도 눌린 채다.
    digital.SetAxes(PadAxes{});
    CHECK(Axis(digital.Snapshot(), GamepadAxis::LeftTrigger) == 1.0f);
    digital.SetKey(android::KeyCodeButtonR2, true);
    digital.SetKey(android::KeyCodeButtonL2, false);
    CHECK(Axis(digital.Snapshot(), GamepadAxis::LeftTrigger) == 0.0f);
    CHECK(Axis(digital.Snapshot(), GamepadAxis::RightTrigger) == 1.0f);
    CHECK(digital.Snapshot().buttons == 0);

    AndroidPadState analog;
    analog.Connect(true);
    PadAxes axes;
    axes.leftTrigger = 0.25f;
    analog.SetAxes(axes);
    analog.SetKey(android::KeyCodeButtonL2, true);
    CHECK(Axis(analog.Snapshot(), GamepadAxis::LeftTrigger) == 0.25f);
    GamepadSnapshot pressed;
    CHECK(!analog.PendingPress(pressed));
}

// 폴링 사이에 눌렀다 뗀 버튼·HAT·디지털 트리거는 한 번 눌린 상태로 보인다.
TEST(AndroidPadState_ShortPressesArePending) {
    AndroidPadState pad;
    pad.Connect(false);
    pad.SetKey(android::KeyCodeButtonB, true);
    GamepadSnapshot pressed;
    // 아직 눌린 채면 지금 상태로 충분하다.
    CHECK(!pad.PendingPress(pressed));

    pad.SetKey(android::KeyCodeButtonA, true);
    pad.SetKey(android::KeyCodeButtonA, false);
    pad.SetKey(android::KeyCodeButtonR2, true);
    pad.SetKey(android::KeyCodeButtonR2, false);
    PadAxes axes;
    axes.hatY = -1.0f;
    pad.SetAxes(axes);
    pad.SetAxes(PadAxes{});
    REQUIRE(pad.PendingPress(pressed));
    CHECK(pressed.connected);
    CHECK(pressed.buttons ==
          (Bit(GamepadButton::East) | Bit(GamepadButton::South) | Bit(GamepadButton::DPadUp)));
    CHECK(Axis(pressed, GamepadAxis::RightTrigger) == 1.0f);

    // 지울 때까지 남는다(큐가 가득 차면 다음 폴링이 다시 낸다).
    CHECK(pad.PendingPress(pressed));
    pad.ClearPending();
    CHECK(!pad.PendingPress(pressed));
    CHECK(pad.Snapshot().buttons == Bit(GamepadButton::East));
    CHECK(Axis(pad.Snapshot(), GamepadAxis::RightTrigger) == 0.0f);
}

// 앉기와 끊기는 앞 장치의 입력을 남기지 않는다.
TEST(AndroidPadState_ConnectAndDisconnectClear) {
    AndroidPadState pad;
    CHECK(!pad.Snapshot().connected);
    pad.Connect(false);
    CHECK(pad.Snapshot().connected);
    pad.SetKey(android::KeyCodeButtonA, true);
    pad.SetKey(android::KeyCodeButtonL2, true);
    PadAxes axes;
    axes.x = 1.0f;
    axes.hatX = 1.0f;
    pad.SetAxes(axes);

    pad.Disconnect();
    GamepadSnapshot pressed;
    CHECK(!pad.PendingPress(pressed));
    const GamepadSnapshot off = pad.Snapshot();
    CHECK(!off.connected && off.buttons == 0);
    for (const float value : off.axes) {
        CHECK(value == 0.0f);
    }

    pad.SetKey(android::KeyCodeButtonA, true);
    pad.Connect(true);
    CHECK(pad.Snapshot().connected && pad.Snapshot().buttons == 0);
    CHECK(!pad.PendingPress(pressed));
}

} // namespace android_pad_state_tests_file
