#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiScreens/VirtualJoystickState.h>

// 화면 터치 조작의 동작 시험이다(Docs/Design/TouchInput.ko.md 5.3절). 화면은 1024 × 512라 길이
// 배율이 1이다. 시간은 모두 인자로 넣는다.
namespace rocks::ui {

namespace {

constexpr Vec2 JoystickScreen{1024.0f, 512.0f};
constexpr float JoystickFrame = 0.1f;

bool JoystickNear(float actual, float expected) noexcept {
    return math::Abs(actual - expected) < 1.0e-4f;
}

bool JoystickNear(Vec2 actual, Vec2 expected) noexcept {
    return JoystickNear(actual.x, expected.x) && JoystickNear(actual.y, expected.y);
}

// 중심 (200, 300), 배경 100 × 100, 엄지 20 × 20, 상호작용 200 × 200인 왼쪽 스틱이다.
VirtualJoystickControl LeftStick() noexcept {
    VirtualJoystickControl control;
    control.center = Vec2{200.0f, 300.0f};
    control.visualSize = Vec2{100.0f, 100.0f};
    control.thumbSize = Vec2{20.0f, 20.0f};
    control.interactionSize = Vec2{200.0f, 200.0f};
    control.mainKey = input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftX);
    control.altKey = input::InputKey::FromGamepadAxis(input::GamepadAxisKey::LeftY);
    return control;
}

// 중심 (800, 300)인 버튼이다.
VirtualJoystickControl JoystickButton(input::InputKey key) noexcept {
    VirtualJoystickControl control = LeftStick();
    control.treatAsButton = true;
    control.center = Vec2{800.0f, 300.0f};
    control.mainKey = key;
    control.altKey = input::InputKey{};
    return control;
}

struct JoystickRig {
    explicit JoystickRig(std::initializer_list<VirtualJoystickControl> controls,
                         const VirtualJoystickSettings& settings) noexcept
        : ok(joystick
                 .SetControls(Span<const VirtualJoystickControl>(controls.begin(), controls.size()),
                              settings)
                 .IsOk()) {
        joystick.SetSize(JoystickScreen);
    }

    SystemAllocator allocator;
    VirtualJoystickState joystick{allocator};
    bool ok = false;
};

float JoystickAxis(const VirtualJoystickOutput& output, input::GamepadAxis axis) noexcept {
    return output.gamepad.axes[static_cast<uint32>(axis)];
}

bool JoystickPressed(const VirtualJoystickOutput& output, input::GamepadButton button) noexcept {
    return (output.gamepad.buttons & (uint32{1} << static_cast<uint32>(button))) != 0;
}

constexpr uint32 LeftStickAxes = (uint32{1} << static_cast<uint32>(input::GamepadAxis::LeftX)) |
                                 (uint32{1} << static_cast<uint32>(input::GamepadAxis::LeftY));

} // namespace

// 위치 값 다섯 구간(UE ResolveRelativePosition): 먼 쪽 길이, 먼 쪽 비율, 0, 비율, 길이. 길이는 긴
// 변 / 1024를 곱한다.
TEST(UiScreens_JoystickPlacesControls) {
    VirtualJoystickControl far = LeftStick();
    far.center = Vec2{-100.0f, -0.25f};
    VirtualJoystickControl near = LeftStick();
    near.center = Vec2{0.25f, 100.0f};
    near.visualSize = Vec2{1.0f, 1.5f};
    near.thumbSize = Vec2{0.0f, -1.0f};
    JoystickRig rig({far, near}, VirtualJoystickSettings{});
    REQUIRE(rig.ok && rig.joystick.ControlCount() == 2);
    CHECK(JoystickNear(rig.joystick.Shape(0).backgroundCenter, Vec2{924.0f, 384.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(1).backgroundCenter, Vec2{256.0f, 100.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(1).backgroundSize, Vec2{1024.0f, 1.5f}));
    CHECK(JoystickNear(rig.joystick.Shape(1).thumbSize, Vec2{0.0f, 0.0f}));
    rig.joystick.SetSize(Vec2{1000.0f, 2048.0f});
    CHECK(JoystickNear(rig.joystick.Shape(0).backgroundCenter, Vec2{800.0f, 1536.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(0).backgroundSize, Vec2{200.0f, 200.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(1).backgroundCenter, Vec2{250.0f, 200.0f}));
    // 배율이 같아도 다시 배치한다.
    rig.joystick.SetSize(Vec2{500.0f, 2048.0f});
    CHECK(JoystickNear(rig.joystick.Shape(1).backgroundCenter, Vec2{125.0f, 200.0f}));
    // 범위 밖 번호는 빈 값이다.
    CHECK(JoystickNear(rig.joystick.Shape(2).backgroundSize, Vec2{}));
}

// 스틱: 누른 자리가 중심이 되고 값은 0이다. 움직이면 반지름 대비 값, 밖으로 나가면 타원 위로
// 자른다. 대각선 끝은 (1, 1)로 편다. 떼면 엄지가 가운데로 오고 보낼 값이 없다.
TEST(UiScreens_JoystickStickValues) {
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    CHECK(!joystick.TakeOutput().gamepad.connected);
    CHECK(!joystick.TouchBegan(0, Vec2{301.0f, 300.0f}));
    CHECK(joystick.TouchBegan(0, Vec2{250.0f, 320.0f}));
    VirtualJoystickOutput output = joystick.TakeOutput();
    CHECK(output.gamepad.connected && output.virtualAxes == LeftStickAxes);
    CHECK(JoystickAxis(output, input::GamepadAxis::LeftX) == 0.0f);
    CHECK(joystick.Shape(0).held);
    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{250.0f, 320.0f}));

    // 오른쪽 절반. 위로 가면 LeftY가 +다.
    CHECK(joystick.TouchMoved(0, Vec2{275.0f, 320.0f}));
    output = joystick.TakeOutput();
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftX), 0.5f));
    CHECK(joystick.TouchMoved(0, Vec2{250.0f, 295.0f}));
    output = joystick.TakeOutput();
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftY), 0.5f));

    // 멀리 나가면 원 위로 자르고 값은 1이다.
    CHECK(joystick.TouchMoved(0, Vec2{900.0f, 320.0f}));
    CHECK(JoystickNear(joystick.Shape(0).thumbCenter, Vec2{300.0f, 320.0f}));
    output = joystick.TakeOutput();
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftX), 1.0f));
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftY), 0.0f));
    CHECK(joystick.TouchMoved(0, Vec2{350.0f, 420.0f}));
    output = joystick.TakeOutput();
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftX), 1.0f));
    CHECK(JoystickNear(JoystickAxis(output, input::GamepadAxis::LeftY), -1.0f));

    CHECK(joystick.TouchEnded(0));
    output = joystick.TakeOutput();
    CHECK(!output.gamepad.connected && output.virtualAxes == 0);
    CHECK(!joystick.Shape(0).held);
    CHECK(JoystickNear(joystick.Shape(0).thumbCenter, Vec2{250.0f, 320.0f}));
    CHECK(!joystick.TouchEnded(0) && !joystick.TouchMoved(0, Vec2{250.0f, 320.0f}));
}

// 타원 배경: 축마다 자기 반지름으로 나누고, inputScale을 곱한다.
TEST(UiScreens_JoystickEllipseAndScale) {
    VirtualJoystickControl control = LeftStick();
    control.visualSize = Vec2{200.0f, 100.0f};
    control.inputScale = Vec2{2.0f, 0.5f};
    JoystickRig rig({control}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    REQUIRE(rig.joystick.TouchBegan(3, Vec2{200.0f, 300.0f}));
    REQUIRE(rig.joystick.TouchMoved(3, Vec2{250.0f, 300.0f}));
    CHECK(JoystickNear(JoystickAxis(rig.joystick.TakeOutput(), input::GamepadAxis::LeftX), 1.0f));
    REQUIRE(rig.joystick.TouchMoved(3, Vec2{200.0f, 200.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(0).thumbCenter, Vec2{200.0f, 250.0f}));
    CHECK(JoystickNear(JoystickAxis(rig.joystick.TakeOutput(), input::GamepadAxis::LeftY), 0.5f));
}

// 화면 가장자리: 누른 자리의 배경 상자와 엄지 상자를 화면 안으로 민다. preventRecenter면 중심이
// 그대로이고 누른 자리가 바로 값이 된다.
TEST(UiScreens_JoystickStaysInsideTheScreen) {
    VirtualJoystickControl control = LeftStick();
    control.center = Vec2{60.0f, 60.0f};
    JoystickRig rig({control}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    REQUIRE(rig.joystick.TouchBegan(0, Vec2{5.0f, 5.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(0).backgroundCenter, Vec2{50.0f, 50.0f}));
    REQUIRE(rig.joystick.TouchMoved(0, Vec2{0.0f, 50.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(0).thumbCenter, Vec2{10.0f, 50.0f}));

    VirtualJoystickSettings fixed;
    fixed.preventRecenter = true;
    JoystickRig still({LeftStick()}, fixed);
    REQUIRE(still.ok);
    REQUIRE(still.joystick.TouchBegan(0, Vec2{225.0f, 300.0f}));
    CHECK(JoystickNear(still.joystick.Shape(0).backgroundCenter, Vec2{200.0f, 300.0f}));
    CHECK(JoystickNear(JoystickAxis(still.joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
}

// 상호작용 상자는 움직인 중심이 아니라 제자리 중심 둘레다. 다시 누르면 새 자리가 중심이다.
TEST(UiScreens_JoystickInteractionBoxStays) {
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    REQUIRE(rig.joystick.TouchBegan(0, Vec2{290.0f, 300.0f}));
    REQUIRE(rig.joystick.TouchEnded(0));
    CHECK(!rig.joystick.TouchBegan(0, Vec2{310.0f, 300.0f}));
    CHECK(rig.joystick.TouchBegan(0, Vec2{110.0f, 300.0f}));
    CHECK(JoystickNear(rig.joystick.Shape(0).backgroundCenter, Vec2{110.0f, 300.0f}));
}

// 버튼: 잡은 동안 눌림이다. 한 프레임 안에 눌렀다 떼도 한 번은 눌림이 나가고(TD27), 취소는 아니다.
TEST(UiScreens_JoystickButtons) {
    using input::GamepadButton;
    using input::InputKey;
    JoystickRig rig({JoystickButton(InputKey::FromGamepadButton(GamepadButton::South))},
                    VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    const Vec2 center{800.0f, 300.0f};
    REQUIRE(joystick.TouchBegan(1, center));
    CHECK(JoystickPressed(joystick.TakeOutput(), GamepadButton::South));
    VirtualJoystickOutput output = joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::South) && output.virtualAxes == 0);
    REQUIRE(joystick.TouchEnded(1));
    CHECK(!joystick.TakeOutput().gamepad.connected);

    REQUIRE(joystick.TouchBegan(1, center));
    REQUIRE(joystick.TouchEnded(1));
    CHECK(JoystickPressed(joystick.TakeOutput(), GamepadButton::South));
    CHECK(!joystick.TakeOutput().gamepad.connected);

    REQUIRE(joystick.TouchBegan(1, center));
    REQUIRE(joystick.TouchCancelled(1));
    CHECK(!joystick.TakeOutput().gamepad.connected);
    REQUIRE(joystick.TouchBegan(1, center));
    joystick.ReleaseAll();
    CHECK(!joystick.TakeOutput().gamepad.connected && !joystick.Shape(0).held);
}

// 키 종류: 축을 가진 버튼은 inputScale.x(TD26), 키보드 버튼은 키 집합, 버튼 키를 가진 스틱은 값이
// 0이 아닌 동안 눌림, None은 아무것도 보내지 않는다.
TEST(UiScreens_JoystickKeyKinds) {
    using input::GamepadAxis;
    using input::GamepadAxisKey;
    using input::GamepadButton;
    using input::InputKey;
    using input::Key;
    const Vec2 center{800.0f, 300.0f};
    VirtualJoystickControl trigger =
        JoystickButton(InputKey::FromGamepadAxis(GamepadAxisKey::RightTrigger));
    trigger.inputScale = Vec2{0.75f, 1.0f};
    JoystickRig axis({trigger}, VirtualJoystickSettings{});
    REQUIRE(axis.ok && axis.joystick.TouchBegan(0, center));
    VirtualJoystickOutput output = axis.joystick.TakeOutput();
    CHECK(JoystickAxis(output, GamepadAxis::RightTrigger) == 0.75f);
    CHECK(output.virtualAxes == uint32{1} << static_cast<uint32>(GamepadAxis::RightTrigger));

    JoystickRig keyboard({JoystickButton(InputKey::FromKey(Key::Space))},
                         VirtualJoystickSettings{});
    REQUIRE(keyboard.ok && keyboard.joystick.TouchBegan(0, center));
    output = keyboard.joystick.TakeOutput();
    CHECK(output.IsKeyDown(Key::Space) && !output.IsKeyDown(Key::W));
    CHECK(!output.gamepad.connected);

    VirtualJoystickControl stick = LeftStick();
    stick.mainKey = InputKey::FromGamepadButton(GamepadButton::DPadRight);
    stick.altKey = InputKey::FromKey(Key::W);
    JoystickRig digital({stick}, VirtualJoystickSettings{});
    REQUIRE(digital.ok && digital.joystick.TouchBegan(0, stick.center));
    output = digital.joystick.TakeOutput();
    CHECK(!JoystickPressed(output, GamepadButton::DPadRight) && !output.IsKeyDown(Key::W));
    REQUIRE(digital.joystick.TouchMoved(0, Vec2{220.0f, 280.0f}));
    output = digital.joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::DPadRight) && output.IsKeyDown(Key::W));

    JoystickRig silent({JoystickButton(InputKey{})}, VirtualJoystickSettings{});
    REQUIRE(silent.ok && silent.joystick.TouchBegan(0, center));
    CHECK(!silent.joystick.TakeOutput().gamepad.connected);
}

// 여러 손가락: 목록 앞의 쉬는 컨트롤이 먼저 잡는다. 한 손가락은 한 컨트롤이다. 같은 키는 버튼이
// 합집합이고 축은 뒤의 잡힌 컨트롤이 이기며, 놓인 컨트롤이 남의 값을 지우지 않는다.
TEST(UiScreens_JoystickManyFingers) {
    VirtualJoystickControl second = LeftStick();
    second.center = Vec2{250.0f, 300.0f};
    JoystickRig rig({LeftStick(), second}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    const Vec2 both{225.0f, 300.0f};
    REQUIRE(joystick.TouchBegan(4, both));
    CHECK(joystick.Shape(0).held && !joystick.Shape(1).held);
    REQUIRE(joystick.TouchBegan(4, both));
    CHECK(!joystick.Shape(1).held);
    REQUIRE(joystick.TouchBegan(5, both));
    CHECK(joystick.Shape(1).held);
    CHECK(!joystick.TouchBegan(6, both));
    REQUIRE(joystick.TouchMoved(4, Vec2{250.0f, 300.0f}));
    REQUIRE(joystick.TouchMoved(5, Vec2{200.0f, 300.0f}));
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), -0.5f));
    REQUIRE(joystick.TouchEnded(5));
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
    CHECK(!joystick.TouchBegan(VirtualJoystickState::MouseFinger + 1, both));
}

// 시작 지연: 지연 동안 사건을 갖지 않고 아무것도 보내지 않는다. 지나면 처음 누른 자리에서 시작한다.
// 그 전에 떼면 버튼도 나가지 않는다.
TEST(UiScreens_JoystickActivationDelay) {
    VirtualJoystickSettings settings;
    settings.activationDelayMs = 150.0f;
    const auto south = input::InputKey::FromGamepadButton(input::GamepadButton::South);
    JoystickRig rig({LeftStick(), JoystickButton(south)}, settings);
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    CHECK(!joystick.TouchBegan(0, Vec2{250.0f, 300.0f}));
    CHECK(!joystick.TouchMoved(0, Vec2{275.0f, 300.0f}));
    joystick.Advance(JoystickFrame);
    CHECK(!joystick.TakeOutput().gamepad.connected && !joystick.Shape(0).held);
    joystick.Advance(JoystickFrame);
    CHECK(joystick.Shape(0).held);
    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{250.0f, 300.0f}));
    CHECK(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX) == 0.0f);
    CHECK(joystick.TouchMoved(0, Vec2{275.0f, 300.0f}));
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
    CHECK(joystick.TouchEnded(0));

    CHECK(!joystick.TouchBegan(1, Vec2{800.0f, 300.0f}));
    joystick.Advance(JoystickFrame);
    CHECK(!joystick.TouchEnded(1));
    joystick.Advance(JoystickFrame);
    CHECK(!joystick.TakeOutput().gamepad.connected);
}

// 불투명도: 닿으면 바로 조작 값, 떼고 timeUntilDeactive 뒤부터 초당 3의 비율로 내려간다. 긴
// 프레임도 목표를 지나치지 않는다(TD21). timeUntilReset 뒤에 중심이 제자리로 간다.
TEST(UiScreens_JoystickOpacityAndReset) {
    VirtualJoystickSettings settings;
    settings.timeUntilDeactiveMs = 250.0f;
    settings.timeUntilResetMs = 250.0f;
    JoystickRig rig({LeftStick()}, settings);
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    CHECK(JoystickNear(joystick.Opacity(), 0.1f));
    REQUIRE(joystick.TouchBegan(0, Vec2{250.0f, 300.0f}));
    CHECK(joystick.Opacity() == 1.0f);
    joystick.Advance(JoystickFrame);
    REQUIRE(joystick.TouchEnded(0));
    // 첫 프레임이 세기를 시작하고, 0.25초가 지나는 네 번째 프레임에 다음 단계로 간다.
    for (uint32 frame = 0; frame < 4; ++frame) {
        joystick.Advance(JoystickFrame);
        CHECK(JoystickNear(joystick.Opacity(), 1.0f));
    }

    joystick.Advance(JoystickFrame);
    CHECK(JoystickNear(joystick.Opacity(), 0.73f));
    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{250.0f, 300.0f}));
    joystick.Advance(1.0f);
    CHECK(JoystickNear(joystick.Opacity(), 0.1f));
    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{200.0f, 300.0f}));

    // timeUntilReset이 0이면 제자리로 돌아가지 않는다.
    settings.timeUntilResetMs = 0.0f;
    const VirtualJoystickControl controls[] = {LeftStick()};
    REQUIRE(joystick.SetControls(Span<const VirtualJoystickControl>(controls, 1), settings));
    REQUIRE(joystick.TouchBegan(0, Vec2{250.0f, 300.0f}));
    joystick.Advance(JoystickFrame);
    REQUIRE(joystick.TouchEnded(0));
    for (uint32 frame = 0; frame < 5; ++frame) {
        joystick.Advance(1.0f);
    }

    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{250.0f, 300.0f}));
    CHECK(JoystickNear(joystick.Opacity(), 0.1f));
}

// 처음 보이기 지연: 그동안 0이고, 닿으면 바로 보인다. preventRecenter면 늘 조작 중이라 지연이 없다.
TEST(UiScreens_JoystickStartupDelay) {
    VirtualJoystickSettings settings;
    settings.startupDelayMs = 150.0f;
    JoystickRig rig({LeftStick()}, settings);
    REQUIRE(rig.ok);
    // 세기 시작 한 번, 0.15초를 넘기는 두 번 뒤에 보이기 시작한다.
    for (uint32 frame = 0; frame < 3; ++frame) {
        rig.joystick.Advance(JoystickFrame);
        CHECK(rig.joystick.Opacity() == 0.0f);
    }

    rig.joystick.SnapOpacity();
    CHECK(JoystickNear(rig.joystick.Opacity(), 0.1f));

    JoystickRig touched({LeftStick()}, settings);
    REQUIRE(touched.ok);
    touched.joystick.SnapOpacity();
    CHECK(touched.joystick.Opacity() == 0.0f);
    REQUIRE(touched.joystick.TouchBegan(0, Vec2{200.0f, 300.0f}));
    CHECK(touched.joystick.Opacity() == 1.0f);

    settings.preventRecenter = true;
    JoystickRig fixed({LeftStick()}, settings);
    REQUIRE(fixed.ok);
    fixed.joystick.Advance(JoystickFrame);
    fixed.joystick.Advance(1.0f);
    CHECK(JoystickNear(fixed.joystick.Opacity(), 1.0f));
}

// 크기 변경: 잡힌 스틱의 값은 그대로다. 잘못된 크기에서는 아무 데도 닿지 않는다.
TEST(UiScreens_JoystickResizeKeepsTheValue) {
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    REQUIRE(rig.joystick.TouchBegan(0, Vec2{200.0f, 300.0f}));
    REQUIRE(rig.joystick.TouchMoved(0, Vec2{225.0f, 300.0f}));
    rig.joystick.SetSize(JoystickScreen * 2.0f);
    CHECK(JoystickNear(rig.joystick.Shape(0).thumbCenter, Vec2{225.0f, 300.0f}));
    CHECK(JoystickNear(JoystickAxis(rig.joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
    rig.joystick.ReleaseAll();
    rig.joystick.SetSize(Vec2{-1.0f, 100.0f});
    CHECK(!rig.joystick.TouchBegan(0, Vec2{0.0f, 0.0f}));
    rig.joystick.SetSize(JoystickScreen);
    CHECK(rig.joystick.TouchBegan(0, Vec2{200.0f, 300.0f}));
}

// 눌러서 옮긴 중심은 크기가 바뀌어도 손가락에 맞는다. 다음 이동에 값이 튀지 않는다.
TEST(UiScreens_JoystickResizeKeepsTheFinger) {
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    REQUIRE(joystick.TouchBegan(0, Vec2{250.0f, 320.0f}));
    REQUIRE(joystick.TouchMoved(0, Vec2{275.0f, 320.0f}));
    joystick.SetSize(JoystickScreen * 2.0f);
    CHECK(JoystickNear(joystick.Shape(0).backgroundCenter, Vec2{225.0f, 320.0f}));
    CHECK(JoystickNear(joystick.Shape(0).touchCenter, Vec2{400.0f, 600.0f}));
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
    REQUIRE(joystick.TouchMoved(0, Vec2{275.0f, 320.0f}));
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));

    // preventRecenter는 늘 제자리 중심이다.
    VirtualJoystickSettings settings;
    settings.preventRecenter = true;
    JoystickRig still({LeftStick()}, settings);
    REQUIRE(still.ok && still.joystick.TouchBegan(0, Vec2{225.0f, 300.0f}));
    still.joystick.SetSize(JoystickScreen * 2.0f);
    CHECK(JoystickNear(still.joystick.Shape(0).backgroundCenter, Vec2{400.0f, 600.0f}));

    // 시작 지연 중에 바뀌면 새 크기에서 누른 자리로 시작한다.
    settings.preventRecenter = false;
    settings.activationDelayMs = 50.0f;
    JoystickRig waiting({LeftStick()}, settings);
    REQUIRE(waiting.ok);
    CHECK(!waiting.joystick.TouchBegan(0, Vec2{250.0f, 300.0f}));
    waiting.joystick.SetSize(JoystickScreen * 2.0f);
    waiting.joystick.Advance(JoystickFrame);
    CHECK(waiting.joystick.Shape(0).held);
    CHECK(JoystickNear(waiting.joystick.Shape(0).backgroundCenter, Vec2{250.0f, 300.0f}));
    CHECK(JoystickNear(waiting.joystick.Shape(0).backgroundSize, Vec2{200.0f, 200.0f}));
}

// 한 프레임 안에 놓았다가 다시 누르면 눌림과 함께 다시 눌림이 나간다. 그냥 누름·뗌에는 없다.
TEST(UiScreens_JoystickRepressInOneFrame) {
    using input::GamepadButton;
    using input::InputKey;
    using input::Key;
    constexpr uint32 South = uint32{1} << static_cast<uint32>(GamepadButton::South);
    const VirtualJoystickControl south =
        JoystickButton(InputKey::FromGamepadButton(GamepadButton::South));
    VirtualJoystickControl space = JoystickButton(InputKey::FromKey(Key::Space));
    space.center = Vec2{500.0f, 300.0f};
    JoystickRig rig({south, space}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    REQUIRE(joystick.TouchBegan(0, south.center));
    REQUIRE(joystick.TouchBegan(1, space.center));
    VirtualJoystickOutput output = joystick.TakeOutput();
    CHECK(output.repressedButtons == 0 && !output.IsKeyRepressed(Key::Space));

    REQUIRE(joystick.TouchEnded(0) && joystick.TouchBegan(0, south.center));
    REQUIRE(joystick.TouchEnded(1) && joystick.TouchBegan(1, space.center));
    output = joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::South) && output.repressedButtons == South);
    CHECK(output.IsKeyDown(Key::Space) && output.IsKeyRepressed(Key::Space));
    output = joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::South) && output.repressedButtons == 0);
    CHECK(output.IsKeyDown(Key::Space) && !output.IsKeyRepressed(Key::Space));

    // 놓기만 하면 다시 눌림이 아니고, 다음 프레임의 누름은 보통 누름이다.
    REQUIRE(joystick.TouchEnded(0));
    output = joystick.TakeOutput();
    CHECK(!output.gamepad.connected && output.repressedButtons == 0);
    REQUIRE(joystick.TouchBegan(0, south.center));
    CHECK(joystick.TakeOutput().repressedButtons == 0);

    // 한 프레임 탭 바로 다음 프레임의 탭도 따로 센다.
    REQUIRE(joystick.TouchEnded(0));
    (void)joystick.TakeOutput();
    REQUIRE(joystick.TouchBegan(0, south.center) && joystick.TouchEnded(0));
    CHECK(joystick.TakeOutput().repressedButtons == 0);
    REQUIRE(joystick.TouchBegan(0, south.center) && joystick.TouchEnded(0));
    CHECK(joystick.TakeOutput().repressedButtons == South);
    CHECK(!joystick.TakeOutput().gamepad.connected);

    // 모두 놓은 뒤 같은 프레임에 다시 눌러도 같다.
    REQUIRE(joystick.TouchBegan(0, south.center));
    (void)joystick.TakeOutput();
    joystick.ReleaseAll();
    REQUIRE(joystick.TouchBegan(0, south.center));
    CHECK(joystick.TakeOutput().repressedButtons == South);
}

// 같은 키를 가진 두 버튼: 하나를 떼도 다른 하나가 누르고 있으면 눌림이 이어지고 놓음이 없다.
TEST(UiScreens_JoystickTwoButtonsOneKey) {
    using input::GamepadButton;
    const VirtualJoystickControl first =
        JoystickButton(input::InputKey::FromGamepadButton(GamepadButton::South));
    VirtualJoystickControl second = first;
    second.center = Vec2{500.0f, 300.0f};
    JoystickRig rig({first, second}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    REQUIRE(joystick.TouchBegan(0, first.center));
    (void)joystick.TakeOutput();
    REQUIRE(joystick.TouchBegan(1, second.center) && joystick.TouchEnded(0));
    VirtualJoystickOutput output = joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::South) && output.repressedButtons == 0);
    // 마지막 버튼까지 뗀 뒤 다른 버튼을 누르면 놓음이 있다.
    REQUIRE(joystick.TouchEnded(1) && joystick.TouchBegan(0, first.center));
    output = joystick.TakeOutput();
    CHECK(JoystickPressed(output, GamepadButton::South) && output.repressedButtons != 0);
    // 그 프레임에 처음 누른 버튼이 마지막으로 놓여도, 보낸 것은 키이므로 놓음이 있다.
    REQUIRE(joystick.TouchBegan(1, second.center) && joystick.TouchEnded(0));
    REQUIRE(joystick.TouchEnded(1) && joystick.TouchBegan(0, first.center));
    CHECK(joystick.TakeOutput().repressedButtons != 0);
}

// 한 프레임 탭은 축과 키보드 키를 가진 버튼도 한 번 나간다.
TEST(UiScreens_JoystickTapKeyKinds) {
    using input::GamepadAxis;
    using input::InputKey;
    const VirtualJoystickControl trigger =
        JoystickButton(InputKey::FromGamepadAxis(input::GamepadAxisKey::RightTrigger));
    VirtualJoystickControl space = JoystickButton(InputKey::FromKey(input::Key::Space));
    space.center = Vec2{500.0f, 300.0f};
    JoystickRig rig({trigger, space}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    REQUIRE(rig.joystick.TouchBegan(0, trigger.center) && rig.joystick.TouchEnded(0));
    REQUIRE(rig.joystick.TouchBegan(0, space.center) && rig.joystick.TouchEnded(0));
    VirtualJoystickOutput output = rig.joystick.TakeOutput();
    CHECK(JoystickAxis(output, GamepadAxis::RightTrigger) == 1.0f);
    CHECK(output.IsKeyDown(input::Key::Space));
    output = rig.joystick.TakeOutput();
    CHECK(!output.gamepad.connected && output.virtualAxes == 0);
    CHECK(!output.IsKeyDown(input::Key::Space));
}

// 지연 중에 취소하거나 모두 놓으면 지연이 지나도 시작하지 않는다. 고정 중심과 지연을 함께 쓰면 처음
// 누른 자리가 값이 된다.
TEST(UiScreens_JoystickDelayCancelled) {
    VirtualJoystickSettings settings;
    settings.activationDelayMs = 150.0f;
    settings.preventRecenter = true;
    JoystickRig rig({LeftStick()}, settings);
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    const Vec2 position{225.0f, 300.0f};
    CHECK(!joystick.TouchBegan(0, position) && joystick.IsHolding(0));
    CHECK(!joystick.TouchCancelled(0) && !joystick.IsHolding(0));
    joystick.Advance(1.0f);
    CHECK(!joystick.Shape(0).held);
    CHECK(!joystick.TouchBegan(0, position));
    joystick.ReleaseAll();
    CHECK(!joystick.IsHolding(0));
    joystick.Advance(1.0f);
    CHECK(!joystick.Shape(0).held && !joystick.TakeOutput().gamepad.connected);
    CHECK(!joystick.TouchBegan(0, position));
    joystick.Advance(1.0f);
    CHECK(JoystickNear(JoystickAxis(joystick.TakeOutput(), input::GamepadAxis::LeftX), 0.5f));
}

// 비유한 자리와 뒤로 가는 시간은 상태를 바꾸지 않는다.
TEST(UiScreens_JoystickBadNumbers) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    VirtualJoystickSettings settings;
    settings.activationDelayMs = 150.0f;
    JoystickRig rig({LeftStick()}, settings);
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    CHECK(!joystick.TouchBegan(0, Vec2{nan, 300.0f}) && !joystick.IsHolding(0));
    CHECK(!joystick.TouchBegan(0, Vec2{200.0f, 300.0f}) && joystick.IsHolding(0));
    joystick.Advance(nan);
    joystick.Advance(-1.0f);
    CHECK(!joystick.Shape(0).held && JoystickNear(joystick.Opacity(), 0.1f));
    joystick.Advance(1.0f);
    REQUIRE(joystick.TouchMoved(0, Vec2{225.0f, 300.0f}));
    CHECK(joystick.TouchMoved(0, Vec2{nan, nan}));
    CHECK(JoystickNear(joystick.Shape(0).thumbCenter, Vec2{225.0f, 300.0f}));
}

// 마우스 손가락은 터치와 겹치지 않는 번호다. 누를 수 있는 상자는 옮긴 중심이 아니라 제자리다.
TEST(UiScreens_JoystickMouseFingerAndTouchBox) {
    constexpr uint32 Mouse = VirtualJoystickState::MouseFinger;
    CHECK(Mouse >= input::MaxTouches);
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    REQUIRE(joystick.TouchBegan(Mouse, Vec2{250.0f, 300.0f}));
    CHECK(joystick.IsHolding(Mouse) && !joystick.IsHolding(0));
    CHECK(!joystick.TouchEnded(0) && joystick.Shape(0).held);
    CHECK(JoystickNear(joystick.Shape(0).touchCenter, Vec2{200.0f, 300.0f}));
    CHECK(JoystickNear(joystick.Shape(0).touchSize, Vec2{200.0f, 200.0f}));
    CHECK(joystick.TouchEnded(Mouse) && !joystick.IsHolding(Mouse));
    CHECK(!joystick.IsHolding(VirtualJoystickState::MouseFinger + 1));
}

// 쓰던 컨트롤을 바꿔도 불투명도는 이어진다. 시작 지연이 있으면 처음부터 다시 나타난다.
TEST(UiScreens_JoystickSwapKeepsOpacity) {
    JoystickRig rig({LeftStick()}, VirtualJoystickSettings{});
    REQUIRE(rig.ok);
    VirtualJoystickState& joystick = rig.joystick;
    REQUIRE(joystick.TouchBegan(0, Vec2{200.0f, 300.0f}));
    joystick.Advance(JoystickFrame);
    const VirtualJoystickControl controls[] = {LeftStick()};
    const Span<const VirtualJoystickControl> next(controls, 1);
    REQUIRE(joystick.SetControls(next, VirtualJoystickSettings{}));
    CHECK(joystick.Opacity() == 1.0f && !joystick.Shape(0).held);
    VirtualJoystickSettings delayed;
    delayed.startupDelayMs = 100.0f;
    REQUIRE(joystick.SetControls(next, delayed));
    CHECK(joystick.Opacity() == 0.0f);
}

// 컨트롤 교체는 잡은 것을 놓는다. 할당 실패면 이전 컨트롤과 잡은 상태가 그대로다.
TEST(UiScreens_JoystickSetControls) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    VirtualJoystickState joystick(failing);
    const VirtualJoystickControl controls[] = {LeftStick(), LeftStick()};
    REQUIRE(joystick.SetControls(Span<const VirtualJoystickControl>(controls, 1),
                                 VirtualJoystickSettings{}));
    joystick.SetSize(JoystickScreen);
    REQUIRE(joystick.TouchBegan(0, Vec2{200.0f, 300.0f}));
    failing.FailOnAttempt(1);
    CHECK(
        joystick
            .SetControls(Span<const VirtualJoystickControl>(controls, 2), VirtualJoystickSettings{})
            .Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(joystick.ControlCount() == 1 && joystick.Shape(0).held);
    REQUIRE(joystick.SetControls(Span<const VirtualJoystickControl>(controls, 2),
                                 VirtualJoystickSettings{}));
    CHECK(joystick.ControlCount() == 2 && !joystick.Shape(0).held);
    CHECK(!joystick.TakeOutput().gamepad.connected);
    CHECK(JoystickNear(joystick.Shape(1).backgroundCenter, Vec2{200.0f, 300.0f}));
}

} // namespace rocks::ui
