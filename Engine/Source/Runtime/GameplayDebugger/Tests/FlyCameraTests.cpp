#include "../Private/FlyCamera.h"
#include "../Private/ReadFlyCameraInput.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <TestSupport/Test.h>

// 자유 카메라의 이동과 조작 시험이다(Docs/Design/GameplayDebugger 5.8절). 게임 없이 돌린다.
namespace rocks::test::fly_camera_tests_file {

namespace {

using detail::FlyCamera;
using detail::FlyCameraInput;
using detail::ReadFlyCameraInput;
using input::GamepadAxis;
using input::GamepadButton;
using input::InputEvent;
using input::InputState;
using input::Key;

constexpr double Step = 1.0 / 60.0;
constexpr double MaxSpeed = 1200.0;
constexpr double Acceleration = 4000.0;
// 최고 속도에 닿기에 넉넉한 프레임 수다.
constexpr int SaturateFrames = 60;

bool Near(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

FlyCameraInput Moving(double x, double y, double z) noexcept {
    FlyCameraInput input;
    input.move = Vec3d(x, y, z);
    return input;
}

FlyCamera At(const Vec3d& location, double yaw = 0.0, double pitch = 0.0) noexcept {
    FlyCamera camera;
    camera.Place(location, Rotator<double>(pitch, yaw, 0.0), 90.0);
    return camera;
}

void Frames(FlyCamera& camera, const FlyCameraInput& input, int count) noexcept {
    for (int index = 0; index < count; ++index) {
        camera.Move(input, Step);
    }
}

// 한 프레임에 간 거리다.
double Travel(FlyCamera& camera, const FlyCameraInput& input) noexcept {
    const Vec3d before = camera.Location();
    camera.Move(input, Step);
    return (camera.Location() - before).Length();
}

// 카메라가 center를 radius만큼 떨어져 바라보는지다.
bool Circles(const FlyCamera& camera, const Vec3d& center, double radius) noexcept {
    const Vec3d offset = center - camera.Location();
    return Near(offset.Length(), radius, 1.0e-6 * radius) &&
           Near(Dot(offset, camera.Rotation().Vector()), radius, 1.0e-6 * radius);
}

} // namespace

// UE SpectatorPawnMovement의 가속, 최고 속도, 감속이다.
TEST(FlyCamera_AcceleratesAndBrakes) {
    FlyCamera camera = At({});
    camera.Move(Moving(1.0, 0.0, 0.0), Step);
    CHECK(Near(camera.Location().x, Acceleration * Step * Step));
    Frames(camera, Moving(1.0, 0.0, 0.0), SaturateFrames);
    CHECK(Near(Travel(camera, Moving(1.0, 0.0, 0.0)), MaxSpeed * Step));
    // 대각선도 더 빠르지 않다.
    Frames(camera, Moving(1.0, 1.0, 1.0), SaturateFrames);
    CHECK(Near(Travel(camera, Moving(1.0, 1.0, 1.0)), MaxSpeed * Step));
    // 스틱을 반만 밀면 최고 속도의 반을 넘지 않는다. UE 식은 그보다 조금 낮은, 가속을
    // turningBoost로 나눈 속도에서 멈춘다.
    Frames(camera, Moving(0.5, 0.0, 0.0), SaturateFrames * 4);
    CHECK(Near(Travel(camera, Moving(0.5, 0.0, 0.0)), Acceleration / 8.0 * Step, 1.0e-3));
    // 감속 12000이면 0.1초 안에 선다.
    Frames(camera, Moving(0.0, 0.0, 0.0), 6);
    CHECK(Travel(camera, {}) == 0.0);
}

// 앞은 보는 방향, 오른쪽은 수평, 위는 월드의 위다.
TEST(FlyCamera_MovesAlongTheView) {
    FlyCamera camera = At({}, 90.0, 30.0);
    camera.Move(Moving(1.0, 0.0, 0.0), Step);
    CHECK(Near(camera.Location().x, 0.0));
    CHECK(Near(camera.Location().z / camera.Location().Length(), 0.5));
    CHECK(camera.Location().y > 0.0);

    camera = At({}, 90.0, 30.0);
    camera.Move(Moving(0.0, 1.0, 0.0), Step);
    CHECK(camera.Location().x < 0.0 && Near(camera.Location().z, 0.0));

    camera = At({}, 90.0, 30.0);
    camera.Move(Moving(0.0, 0.0, 1.0), Step);
    CHECK(camera.Location().z > 0.0 && Near(camera.Location().y, 0.0));
}

TEST(FlyCamera_ChangesTheSpeed) {
    FlyCamera camera = At({});
    FlyCameraInput faster;
    faster.speedSteps = 2.0;
    camera.Move(faster, Step);
    CHECK(camera.SpeedScale() == 2.0);
    Frames(camera, Moving(1.0, 0.0, 0.0), SaturateFrames);
    CHECK(Near(Travel(camera, Moving(1.0, 0.0, 0.0)), MaxSpeed * 2.0 * Step));

    faster.speedSteps = 1000.0;
    camera.Move(faster, Step);
    CHECK(camera.SpeedScale() == FlyCamera::MaxSpeedScale);
    faster.speedSteps = -1000.0;
    camera.Move(faster, Step);
    CHECK(camera.SpeedScale() == FlyCamera::SpeedStep);
}

// 멈췄다 이어진 긴 프레임에도 멀리 가지 않는다. 시간이 가지 않으면 움직이지 않는다.
TEST(FlyCamera_LimitsLongFrames) {
    FlyCamera camera = At({});
    camera.Move(Moving(1.0, 0.0, 0.0), 30.0);
    CHECK(camera.Location().x > 0.0);
    CHECK(camera.Location().x <= MaxSpeed * FlyCamera::MaxStepSeconds + 1.0e-6);
    camera = At({});
    camera.Move(Moving(1.0, 0.0, 0.0), 0.0);
    CHECK(camera.Location() == Vec3d());
}

TEST(FlyCamera_LimitsTheViewAndTheFov) {
    FlyCamera camera;
    camera.Place(Vec3d(1.0, 2.0, 3.0), Rotator<double>(120.0, 170.0, 45.0), 200.0);
    CHECK(camera.Location() == Vec3d(1.0, 2.0, 3.0));
    CHECK(camera.Rotation().pitch == FlyCamera::MaxPitch && camera.Rotation().roll == 0.0);
    CHECK(camera.Fov() == FlyCamera::MaxFov);

    FlyCameraInput look;
    look.yawDegrees = 20.0;
    look.pitchDegrees = -500.0;
    look.fovDegrees = -500.0;
    camera.Move(look, Step);
    CHECK(Near(camera.Rotation().yaw, -170.0));
    CHECK(camera.Rotation().pitch == -FlyCamera::MaxPitch);
    CHECK(camera.Fov() == FlyCamera::MinFov);

    look = {};
    look.yawRate = 45.0;
    look.pitchRate = 45.0;
    look.fovRate = 30.0;
    camera = At({});
    Frames(camera, look, 60);
    CHECK(Near(camera.Rotation().yaw, 45.0) && Near(camera.Rotation().pitch, 45.0));
    CHECK(Near(camera.Fov(), 120.0));
}

// 옆과 위로 가면 거리를 지키며 돌고, 앞으로 가면 가까워진다.
TEST(FlyCamera_OrbitsAroundACenter) {
    const Vec3d center(500.0, 0.0, 0.0);
    FlyCamera camera = At({}, 40.0);
    camera.StartOrbit(center);
    CHECK(camera.IsOrbiting() && Near(camera.Rotation().yaw, 0.0));
    CHECK(Circles(camera, center, 500.0) && Near(camera.Location().x, 0.0));

    Frames(camera, Moving(0.0, 1.0, 0.0), 30);
    CHECK(Circles(camera, center, 500.0));
    CHECK(camera.Location().y > 100.0 && camera.Rotation().yaw < -10.0);
    Frames(camera, Moving(0.0, 0.0, 1.0), SaturateFrames * 3);
    CHECK(Circles(camera, center, 500.0));
    CHECK(Near(camera.Rotation().pitch, -FlyCamera::MaxOrbitPitch));

    FlyCameraInput look;
    look.yawDegrees = 90.0;
    look.pitchDegrees = 500.0;
    camera.Move(look, Step);
    CHECK(Circles(camera, center, 500.0));
    CHECK(Near(camera.Rotation().pitch, FlyCamera::MaxOrbitPitch));
    // 끝에 닿은 채 아래로 밀다가도 위로 밀면 바로 떨어진다.
    Frames(camera, Moving(0.0, 0.0, -1.0), SaturateFrames);
    camera.Move(Moving(0.0, 0.0, 1.0), Step);
    CHECK(camera.Rotation().pitch < FlyCamera::MaxOrbitPitch - 1.0e-3);

    Frames(camera, Moving(1.0, 0.0, 0.0), SaturateFrames * 3);
    CHECK(Circles(camera, center, FlyCamera::MinOrbitRadius));
    Frames(camera, Moving(-1.0, 0.0, 0.0), SaturateFrames);
    CHECK((center - camera.Location()).Length() > 500.0);
}

// 중심이 움직이면 따라간다. 멈추면 그 자리에서 자유롭게 난다.
TEST(FlyCamera_FollowsTheOrbitCenter) {
    FlyCamera camera = At({});
    camera.StartOrbit(Vec3d(500.0, 0.0, 0.0));
    camera.MoveOrbitCenter(Vec3d(600.0, 50.0, 0.0));
    camera.Move({}, Step);
    CHECK(Near(camera.Location().x, 100.0) && Near(camera.Location().y, 50.0));
    CHECK(Near(camera.Rotation().yaw, 0.0));

    Frames(camera, Moving(0.0, 1.0, 0.0), 10);
    camera.StopOrbit();
    const Vec3d stopped = camera.Location();
    camera.Move({}, Step);
    CHECK(!camera.IsOrbiting() && camera.Location() == stopped);
}

// 중심에 붙어 있으면 보던 방향으로 최소 거리만큼 물러난다. 바로 위에서도 시작할 수 있다.
TEST(FlyCamera_StartsAnOrbitAnywhere) {
    FlyCamera camera = At(Vec3d(10.0, 0.0, 0.0), 90.0);
    camera.StartOrbit(Vec3d(10.0, 0.0, 0.0));
    CHECK(Circles(camera, Vec3d(10.0, 0.0, 0.0), FlyCamera::MinOrbitRadius));
    CHECK(Near(camera.Location().y, -FlyCamera::MinOrbitRadius));

    camera = At(Vec3d(0.0, 0.0, 200.0));
    camera.StartOrbit({});
    CHECK(Circles(camera, {}, 200.0));
    CHECK(Near(camera.Rotation().pitch, -FlyCamera::MaxOrbitPitch));
}

TEST(FlyCameraInput_ReadsTheKeyboardAndTheMouse) {
    InputState state;
    const auto read = [&](std::initializer_list<InputEvent> events) noexcept {
        state.BeginFrame(Span<const InputEvent>(events.begin(), events.size()));
        return ReadFlyCameraInput(state, 0);
    };
    FlyCameraInput input =
        read({InputEvent::KeyDown(Key::W), InputEvent::KeyDown(Key::A), InputEvent::KeyDown(Key::E),
              InputEvent::KeyDown(Key::Right), InputEvent::MouseMoveRelative(0, 0, 10.0f, 20.0f),
              InputEvent::MouseWheel(1.0f), InputEvent::KeyDown(Key::Comma)});
    CHECK(input.move == Vec3d(1.0, -1.0, 1.0));
    CHECK(Near(input.yawDegrees, 1.75) && Near(input.pitchDegrees, -3.5));
    CHECK(input.yawRate == FlyCamera::TurnDegreesPerSecond && input.speedSteps == 1.0);
    CHECK(input.fovDegrees == FlyCamera::FovDegreesPerPress && input.fovRate == 0.0);

    // 누르고 있으면 초당 바뀐다. 맞은편 키는 서로 지운다. 화살표를 더해도 1을 넘지 않는다.
    input = read(
        {InputEvent::KeyDown(Key::Up), InputEvent::KeyDown(Key::D), InputEvent::KeyDown(Key::Q)});
    CHECK(input.move == Vec3d(1.0, 0.0, 0.0));
    CHECK(input.fovDegrees == 0.0 && input.fovRate == FlyCamera::FovDegreesPerSecond);
    CHECK(input.yawDegrees == 0.0 && input.speedSteps == 0.0);

    input = read({InputEvent::FocusLost()});
    input = read({InputEvent::KeyDown(Key::Down), InputEvent::KeyDown(Key::Space),
                  InputEvent::KeyDown(Key::Left), InputEvent::KeyDown(Key::Period)});
    CHECK(input.move == Vec3d(-1.0, 0.0, 1.0));
    CHECK(input.yawRate == -FlyCamera::TurnDegreesPerSecond && input.fovDegrees == -1.0);
    input = read({InputEvent::FocusLost()});
    input = read({InputEvent::KeyDown(Key::S), InputEvent::KeyDown(Key::C)});
    CHECK(input.move == Vec3d(-1.0, 0.0, -1.0));
}

// 그 플레이어의 패드만 읽는다.
TEST(FlyCameraInput_ReadsTheGamepad) {
    input::GamepadSnapshot pad;
    pad.connected = true;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = -1.0f;
    pad.axes[static_cast<uint32>(GamepadAxis::RightY)] = 1.0f;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftTrigger)] = 1.0f;
    pad.buttons = (1u << static_cast<uint32>(GamepadButton::LeftShoulder)) |
                  (1u << static_cast<uint32>(GamepadButton::DPadUp));
    const InputEvent event = InputEvent::Gamepad(1, pad);
    InputState state;
    state.BeginFrame(Span<const InputEvent>(&event, 1));
    FlyCameraInput input = ReadFlyCameraInput(state, 1);
    CHECK(Near(input.move.y, -1.0) && Near(input.move.z, -1.0) && input.move.x == 0.0);
    CHECK(Near(input.pitchRate, FlyCamera::TurnDegreesPerSecond) && input.yawRate == 0.0);
    CHECK(input.speedSteps == -1.0 && input.fovDegrees == FlyCamera::FovDegreesPerPress);

    pad = {};
    pad.connected = true;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftY)] = 1.0f;
    pad.axes[static_cast<uint32>(GamepadAxis::RightX)] = 1.0f;
    pad.axes[static_cast<uint32>(GamepadAxis::RightTrigger)] = 1.0f;
    pad.buttons = (1u << static_cast<uint32>(GamepadButton::RightShoulder)) |
                  (1u << static_cast<uint32>(GamepadButton::DPadDown));
    const InputEvent opposite = InputEvent::Gamepad(1, pad);
    state.BeginFrame(Span<const InputEvent>(&opposite, 1));
    input = ReadFlyCameraInput(state, 1);
    CHECK(Near(input.move.x, 1.0) && Near(input.move.z, 1.0) && input.move.y == 0.0);
    CHECK(Near(input.yawRate, FlyCamera::TurnDegreesPerSecond) && input.pitchRate == 0.0);
    CHECK(input.speedSteps == 1.0 && input.fovDegrees == -FlyCamera::FovDegreesPerPress);

    input = ReadFlyCameraInput(state, 0);
    CHECK(input.move == Vec3d() && input.speedSteps == 0.0 && input.fovDegrees == 0.0);
}

} // namespace rocks::test::fly_camera_tests_file
