#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <TestSupport/Test.h>

// 편집 viewport 조작 시험이다(Docs/Design/RocksStrata 37.11절 3·7): 원근 끌기 넷·가운데
// 반전(37.15절 2)·pitch 자르기, orbit 셋(LookAt 다시 놓기·거리 유지·당기기가 LookAt을 넘지
// 않음·평행 이동), 직교 잡아 끌기·확대·휠 포인터 고정, 원근 휠 96 cm·비행 중 ±10%, 비행 켜짐 조건,
// 키 처리 답, 비행 물리(한 Tick 값·dt 자르기·멈춤)·화각(범위·되돌림), 모두 놓기, cut·판, 설정 범위.

using namespace rocks;

namespace editor_viewport_navigation_tests_file {

using editor::EditorViewportAxes;
using editor::EditorViewportAxesOf;
using editor::EditorViewportButton;
using editor::EditorViewportCamera;
using editor::EditorViewportModifiers;
using editor::EditorViewportNavigation;
using editor::EditorViewportType;

namespace {

constexpr double NavigationTolerance = 1.0e-6;
// 기본 원근 카메라의 앞 방향이다(pitch −15, yaw −90).
const Vec3d DefaultForward(0.0, -0.96592582628906831, -0.25881904510252074);

bool Near(double a, double b, double tolerance = NavigationTolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

bool NearVec(const Vec3d& a, const Vec3d& b, double tolerance = NavigationTolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}

EditorViewportModifiers Alt() noexcept {
    return EditorViewportModifiers{.alt = true};
}

EditorViewportModifiers Control() noexcept {
    return EditorViewportModifiers{.control = true};
}

EditorViewportModifiers Shift() noexcept {
    return EditorViewportModifiers{.shift = true};
}

// pitch 한계(UE 90 − KINDA_SMALL_NUMBER)다.
constexpr double PitchLimit = 90.0 - 1.0e-4;

} // namespace

TEST(EditorViewport_NavigationDefaults) {
    EditorViewportNavigation navigation;
    const EditorViewportCamera& camera = navigation.Camera();
    CHECK(camera.type == EditorViewportType::Perspective);
    CHECK(NearVec(camera.perspective.location, Vec3d(0.0, 1024.0, 512.0)));
    CHECK(Near(camera.perspective.rotation.pitch, -15.0));
    CHECK(Near(camera.perspective.rotation.yaw, -90.0));
    CHECK(Near(camera.fovDegrees, 90.0));
    CHECK(Near(camera.orthoZoom, 10000.0));
    CHECK(navigation.CameraSpeed() == 1.0f);
    CHECK(navigation.MouseScrollCameraSpeed() == 5);
    CHECK(NearVec(camera.perspective.rotation.Vector(), DefaultForward));
    // 처음 view는 cut이고 한 번만이다.
    CHECK(navigation.TakeCut());
    CHECK(!navigation.TakeCut());
}

TEST(EditorViewport_NavigationPerspectiveDrags) {
    // 오른쪽만 = 둘러보기(창 아래 + → UE 위 +).
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(10.0f, -5.0f), {});
        const EditorViewportCamera& camera = navigation.Camera();
        CHECK(Near(camera.perspective.rotation.yaw, -88.0));
        CHECK(Near(camera.perspective.rotation.pitch, -14.0));
        CHECK(NearVec(camera.perspective.location, Vec3d(0.0, 1024.0, 512.0)));
        // LookAt은 같은 거리로 새 앞에 있다.
        const Vec3d toLook = camera.perspective.lookAt - camera.perspective.location;
        CHECK(Near(toLook.Length(), Vec3d(0.0, 1024.0, 512.0).Length(), 1.0e-6));
        CHECK(NearVec(toLook * (1.0 / toLook.Length()), camera.perspective.rotation.Vector()));
    }

    // 왼쪽만 = 수평 앞뒤 + 좌우 회전(이동은 옛 yaw로).
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.MouseMove(Vec2(5.0f, -10.0f), {});
        const EditorViewportCamera& camera = navigation.Camera();
        CHECK(NearVec(camera.perspective.location, Vec3d(0.0, 1014.0, 512.0)));
        CHECK(Near(camera.perspective.rotation.yaw, -89.0));
        CHECK(Near(camera.perspective.rotation.pitch, -15.0));
    }

    // 가운데 = 카메라 기준 평행 이동(오른쪽 (1, 0, 0), 위 (0, −sin 15°, cos 15°)).
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Middle);
        navigation.MouseMove(Vec2(4.0f, -3.0f), {});
        const Vec3d moved = navigation.Camera().perspective.location - Vec3d(0.0, 1024.0, 512.0);
        CHECK(NearVec(moved, Vec3d(4.0, -3.0 * 0.25881904510252074, 3.0 * 0.96592582628906831)));
    }

    // 가운데 끌기 반전(37.15절 2 — UE bInvertMiddleMousePan)은 같은 끌기의 이동 부호만 뒤집는다.
    {
        EditorViewportNavigation navigation;
        CHECK(!navigation.InvertMiddleMousePan());
        navigation.SetInvertMiddleMousePan(true);
        CHECK(navigation.InvertMiddleMousePan());
        navigation.ButtonDown(EditorViewportButton::Middle);
        navigation.MouseMove(Vec2(4.0f, -3.0f), {});
        const Vec3d moved = navigation.Camera().perspective.location - Vec3d(0.0, 1024.0, 512.0);
        CHECK(NearVec(moved, Vec3d(-4.0, 3.0 * 0.25881904510252074, -3.0 * 0.96592582628906831)));
    }

    // 반전은 Alt + 가운데(orbit 평행 이동)·왼쪽+오른쪽을 바꾸지 않는다.
    {
        EditorViewportNavigation navigation;
        navigation.SetInvertMiddleMousePan(true);
        navigation.ButtonDown(EditorViewportButton::Middle);
        navigation.MouseMove(Vec2(1.0f, 0.0f), Alt());
        const Vec3d location = navigation.Camera().perspective.location;
        navigation.MouseMove(Vec2(6.0f, -4.0f), Alt());
        const EditorViewportAxes axes =
            EditorViewportAxesOf(navigation.Camera().perspective.rotation);
        CHECK(NearVec(navigation.Camera().perspective.location - location,
                      axes.right * 6.0 + axes.up * 4.0));
        navigation.ButtonUp(EditorViewportButton::Middle);
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.ButtonDown(EditorViewportButton::Right);
        const Vec3d before = navigation.Camera().perspective.location;
        navigation.MouseMove(Vec2(10.0f, 0.0f), {});
        const double yaw = math::DegreesToRadians(navigation.Camera().perspective.rotation.yaw);
        CHECK(NearVec(navigation.Camera().perspective.location - before,
                      Vec3d(-10.0 * math::Sin(yaw), 10.0 * math::Cos(yaw), 0.0)));
    }

    // 왼쪽+오른쪽 = 세계 평행 이동(−dx sin yaw, dx cos yaw, dy).
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(10.0f, -2.0f), {});
        const Vec3d moved = navigation.Camera().perspective.location - Vec3d(0.0, 1024.0, 512.0);
        CHECK(NearVec(moved, Vec3d(10.0, 0.0, 2.0)));
        CHECK(Near(navigation.Camera().perspective.rotation.yaw, -90.0));
    }

    // 끌기는 카메라 속도를 곱한다.
    {
        EditorViewportNavigation navigation;
        REQUIRE(navigation.SetCameraSpeed(2.0f));
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(10.0f, 0.0f), {});
        CHECK(NearVec(navigation.Camera().perspective.location, Vec3d(20.0, 1024.0, 512.0)));
    }

    // 단추가 없으면 이동은 아무 일도 하지 않는다.
    {
        EditorViewportNavigation navigation;
        const uint64 revision = navigation.Revision();
        navigation.MouseMove(Vec2(10.0f, 10.0f), {});
        CHECK(navigation.Revision() == revision);
    }
}

TEST(EditorViewport_NavigationPitchClamp) {
    EditorViewportNavigation navigation;
    navigation.ButtonDown(EditorViewportButton::Right);
    navigation.MouseMove(Vec2(0.0f, -1000.0f), {});
    CHECK(Near(navigation.Camera().perspective.rotation.pitch, PitchLimit));
    navigation.MouseMove(Vec2(0.0f, 2000.0f), {});
    CHECK(Near(navigation.Camera().perspective.rotation.pitch, -PitchLimit));
    // yaw는 (−180, 180]으로 감긴다.
    navigation.MouseMove(Vec2(1000.0f, 0.0f), {});
    const double yaw = navigation.Camera().perspective.rotation.yaw;
    CHECK(yaw > -180.0 && yaw <= 180.0);
    CHECK(Near(yaw, 110.0));
}

TEST(EditorViewport_NavigationOrbit) {
    // 시작 때 LookAt을 앞 직선에 다시 놓고, 왼쪽 끌기는 거리를 지키며 돈다.
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.MouseMove(Vec2(10.0f, 0.0f), Alt());
        const EditorViewportCamera& camera = navigation.Camera();
        const double distance = Dot(Vec3d() - Vec3d(0.0, 1024.0, 512.0), DefaultForward);
        const Vec3d pivot = Vec3d(0.0, 1024.0, 512.0) + DefaultForward * distance;
        CHECK(NearVec(camera.perspective.lookAt, pivot));
        CHECK(Near(camera.perspective.rotation.yaw, -88.0));
        CHECK(Near((camera.perspective.lookAt - camera.perspective.location).Length(), distance,
                   1.0e-6));
        CHECK(NearVec(camera.perspective.location,
                      pivot - camera.perspective.rotation.Vector() * distance));
        // 위로 끌면 카메라가 아래로 돌아 올려다본다(UE ComputeOrbitMatrix — 카메라가 내려간다).
        const double heightBefore = navigation.Camera().perspective.location.z;
        navigation.MouseMove(Vec2(0.0f, -10.0f), Alt());
        CHECK(Near(navigation.Camera().perspective.rotation.pitch, -13.0));
        CHECK(NearVec(navigation.Camera().perspective.lookAt, pivot));
        CHECK(navigation.Camera().perspective.location.z < heightBefore);
        CHECK(NearVec(navigation.Camera().perspective.location,
                      pivot - navigation.Camera().perspective.rotation.Vector() * distance));
    }

    // 오른쪽 = 당기기(LookAt을 지나지 않는다).
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(100.0f, 0.0f), Alt());
        const EditorViewportCamera& camera = navigation.Camera();
        const double distance = Dot(Vec3d() - Vec3d(0.0, 1024.0, 512.0), DefaultForward);
        CHECK(Near((camera.perspective.lookAt - camera.perspective.location).Length(),
                   distance - 100.0, 1.0e-6));
        navigation.MouseMove(Vec2(100000.0f, 0.0f), Alt());
        CHECK(
            Near((navigation.Camera().perspective.lookAt - navigation.Camera().perspective.location)
                     .Length(),
                 0.0, 1.0e-6));
    }

    // 가운데 = LookAt과 카메라를 같이 옮긴다.
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Middle);
        navigation.MouseMove(Vec2(1.0f, 0.0f), Alt());
        const EditorViewportCamera& before = navigation.Camera();
        const Vec3d location = before.perspective.location;
        const Vec3d lookAt = before.perspective.lookAt;
        navigation.MouseMove(Vec2(6.0f, -4.0f), Alt());
        const EditorViewportAxes axes =
            EditorViewportAxesOf(navigation.Camera().perspective.rotation);
        const Vec3d expected = axes.right * 6.0 + axes.up * 4.0;
        CHECK(NearVec(navigation.Camera().perspective.location - location, expected));
        CHECK(NearVec(navigation.Camera().perspective.lookAt - lookAt, expected));
    }

    // LookAt이 카메라 뒤에 있으면 최소 거리 10 cm로 앞에 놓는다.
    {
        EditorViewportNavigation navigation;
        EditorViewportCamera camera;
        camera.perspective.lookAt = camera.perspective.location - DefaultForward * 50.0;
        REQUIRE(navigation.SetCamera(camera));
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.MouseMove(Vec2(0.0f, 0.0001f), Alt());
        const EditorViewportCamera& orbited = navigation.Camera();
        CHECK(Near((orbited.perspective.lookAt - orbited.perspective.location).Length(), 10.0,
                   1.0e-6));
    }

    // orbit은 Alt만이다(UE ShouldOrbitCamera). Ctrl이 섞이면(Alt 유무와 무관) 카메라를 움직이지
    // 않고, Alt + Shift는 보통 끌기다(오른쪽 = 둘러보기).
    {
        EditorViewportNavigation navigation;
        const uint64 revision = navigation.Revision();
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(10.0f, 0.0f), Control());
        navigation.MouseMove(Vec2(10.0f, 0.0f),
                             EditorViewportModifiers{.control = true, .alt = true});
        CHECK(navigation.Revision() == revision);
        navigation.MouseMove(Vec2(10.0f, 0.0f),
                             EditorViewportModifiers{.shift = true, .alt = true});
        CHECK(Near(navigation.Camera().perspective.rotation.yaw, -88.0));
        CHECK(NearVec(navigation.Camera().perspective.location, Vec3d(0.0, 1024.0, 512.0)));
    }
}

TEST(EditorViewport_NavigationOrtho) {
    constexpr double UnitsPerPixel = 10000.0 / 7500.0;
    // 오른쪽 = 잡아 끌기(Top: 화면 오른쪽 −Y, 위 −X).
    {
        EditorViewportNavigation navigation;
        navigation.SetViewportType(EditorViewportType::Top);
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(30.0f, 0.0f), {});
        CHECK(NearVec(navigation.Camera().ortho.location, Vec3d(0.0, 30.0 * UnitsPerPixel, 0.0)));
        navigation.MouseMove(Vec2(0.0f, 15.0f), {});
        CHECK(NearVec(navigation.Camera().ortho.location,
                      Vec3d(-15.0 * UnitsPerPixel, 30.0 * UnitsPerPixel, 0.0)));
        // 원근 변환은 그대로다.
        CHECK(NearVec(navigation.Camera().perspective.location, Vec3d(0.0, 1024.0, 512.0)));
    }

    // 왼쪽+오른쪽 = 확대(UE: 비율 1 + |픽셀| ÷ 200, 위로 끌면 확대 값이 커져 멀어진다). 가로
    // 이동은 확대를 바꾸지 않는다.
    {
        EditorViewportNavigation navigation;
        navigation.SetViewportType(EditorViewportType::Left);
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(0.0f, -10.0f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 10000.0 * 1.05));
        navigation.MouseMove(Vec2(0.0f, 20.0f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 10000.0 * 1.05 / 1.1));
        const uint64 revision = navigation.Revision();
        navigation.MouseMove(Vec2(30.0f, 0.0f), {});
        CHECK(navigation.Revision() == revision);
        // 아래로 크게 끌면 최소 확대, 위로 크게 끌면 최대 확대에서 멈춘다.
        navigation.MouseMove(Vec2(0.0f, 1.0e9f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 250.0));
        EditorViewportCamera camera = navigation.Camera();
        camera.orthoZoom = 1.0e24;
        REQUIRE(navigation.SetCamera(camera));
        navigation.MouseMove(Vec2(0.0f, -1.0e9f), {});
        CHECK(navigation.Camera().orthoZoom == 1.0e25);
    }

    // Ctrl 끌기는 카메라를 움직이지 않는다(UE ShouldPanOrDollyCamera).
    {
        EditorViewportNavigation navigation;
        navigation.SetViewportType(EditorViewportType::Top);
        const uint64 revision = navigation.Revision();
        navigation.ButtonDown(EditorViewportButton::Right);
        navigation.MouseMove(Vec2(30.0f, 10.0f), Control());
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.MouseMove(Vec2(0.0f, 10.0f), Control());
        CHECK(navigation.Revision() == revision);
    }

    // 왼쪽만은 marquee(ST9c) — 카메라를 바꾸지 않는다. orbit도 없다.
    {
        EditorViewportNavigation navigation;
        navigation.SetViewportType(EditorViewportType::Front);
        const uint64 revision = navigation.Revision();
        navigation.ButtonDown(EditorViewportButton::Left);
        navigation.MouseMove(Vec2(30.0f, 10.0f), {});
        navigation.MouseMove(Vec2(30.0f, 10.0f), Alt());
        CHECK(navigation.Revision() == revision);
    }

    // 휠 = 1.125배, 포인터 아래 점을 고정한다.
    {
        EditorViewportNavigation navigation;
        navigation.SetViewportType(EditorViewportType::Top);
        navigation.Wheel(1.0f, Vec2(400.0f, 300.0f), Vec2(800.0f, 600.0f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 10000.0 / 1.125));
        CHECK(NearVec(navigation.Camera().ortho.location, Vec3d()));
        navigation.Wheel(-1.0f, Vec2(400.0f, 300.0f), Vec2(800.0f, 600.0f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 10000.0));

        // 가운데에서 오른쪽 100, 위 50 픽셀 자리의 월드 점이 그대로다.
        const EditorViewportAxes axes = EditorViewportAxesOf(navigation.Camera().ViewRotation());
        const auto pointUnderCursor = [&]() noexcept {
            const EditorViewportCamera& camera = navigation.Camera();
            return camera.ortho.location +
                   (axes.right * 100.0 + axes.up * 50.0) * camera.OrthoUnitsPerPixel();
        };

        const Vec3d before = pointUnderCursor();
        // 두 칸은 칸마다 곱한다(1.125²).
        navigation.Wheel(2.0f, Vec2(500.0f, 250.0f), Vec2(800.0f, 600.0f), {});
        CHECK(Near(navigation.Camera().orthoZoom, 10000.0 / (1.125 * 1.125)));
        CHECK(NearVec(pointUnderCursor(), before, 1.0e-6));
    }
}

TEST(EditorViewport_NavigationWheelPerspective) {
    // 비행이 아니면 앞으로 96 cm(옛 테이블 3 × 32), LookAt은 그대로다.
    {
        EditorViewportNavigation navigation;
        const Vec3d lookAt = navigation.Camera().perspective.lookAt;
        navigation.Wheel(1.0f, Vec2(), Vec2(), {});
        CHECK(NearVec(navigation.Camera().perspective.location,
                      Vec3d(0.0, 1024.0, 512.0) + DefaultForward * 96.0));
        CHECK(NearVec(navigation.Camera().perspective.lookAt, lookAt));
        navigation.Wheel(-1.0f, Vec2(), Vec2(), {});
        CHECK(NearVec(navigation.Camera().perspective.location, Vec3d(0.0, 1024.0, 512.0)));
        REQUIRE(navigation.SetMouseScrollCameraSpeed(8));
        navigation.Wheel(1.0f, Vec2(), Vec2(), {});
        CHECK(NearVec(navigation.Camera().perspective.location,
                      Vec3d(0.0, 1024.0, 512.0) + DefaultForward * 1024.0));
    }

    // 비행 중이면 속도를 ±10% 바꾸고 카메라는 그대로다.
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Right);
        const uint64 revision = navigation.Revision();
        navigation.Wheel(1.0f, Vec2(), Vec2(), {});
        CHECK(Near(navigation.CameraSpeed(), 1.1, 1.0e-6));
        navigation.Wheel(-1.0f, Vec2(), Vec2(), {});
        CHECK(Near(navigation.CameraSpeed(), 0.99, 1.0e-6));
        CHECK(navigation.Revision() == revision);
        REQUIRE(navigation.SetCameraSpeed(10000.0f));
        navigation.Wheel(1.0f, Vec2(), Vec2(), {});
        CHECK(navigation.CameraSpeed() == 10000.0f);
    }
}

TEST(EditorViewport_NavigationFlightConditions) {
    EditorViewportNavigation navigation;
    CHECK(!navigation.IsFlightActive({}));
    navigation.ButtonDown(EditorViewportButton::Right);
    CHECK(navigation.IsFlightActive({}));
    CHECK(!navigation.IsFlightActive(Control()));
    CHECK(!navigation.IsFlightActive(Alt()));
    CHECK(!navigation.IsFlightActive(Shift()));
    navigation.ButtonUp(EditorViewportButton::Right);
    navigation.ButtonDown(EditorViewportButton::Left);
    CHECK(navigation.IsFlightActive({}));
    navigation.ButtonUp(EditorViewportButton::Left);
    navigation.ButtonDown(EditorViewportButton::Middle);
    CHECK(navigation.IsFlightActive({}));
    navigation.SetViewportType(EditorViewportType::Top);
    CHECK(!navigation.IsFlightActive({}));
}

TEST(EditorViewport_NavigationKeys) {
    EditorViewportNavigation navigation;
    // 비행 키는 비행 켜짐일 때만 쓴다고 답하지만 상태는 기억한다(단추를 누르면 바로 움직인다).
    CHECK(!navigation.KeyDown(input::Key::W, {}));
    CHECK(navigation.IsKeyDown(input::Key::W));
    // 단추 없이 눌린 비행 키는 프레임을 깨우지 않는다.
    CHECK(!navigation.NeedsTick());
    navigation.ButtonDown(EditorViewportButton::Right);
    CHECK(navigation.NeedsTick());
    CHECK(navigation.KeyDown(input::Key::A, {}));
    CHECK(!navigation.KeyDown(input::Key::S, Control()));
    // 화살표·PageUp·PageDown은 원근·수정키 없음이면 늘 쓴다.
    navigation.ButtonUp(EditorViewportButton::Right);
    CHECK(navigation.KeyDown(input::Key::Up, {}));
    CHECK(navigation.KeyDown(input::Key::PageDown, {}));
    CHECK(!navigation.KeyDown(input::Key::Left, Shift()));
    // 조작 키가 아니면 거짓이고 기억하지 않는다.
    CHECK(!navigation.KeyDown(input::Key::Escape, {}));
    CHECK(!navigation.IsKeyDown(input::Key::Escape));
    // 놓기는 누름을 가져간 키만 가져간다(W 누름은 비행 전이라 다른 처리기 몫이었다).
    CHECK(!navigation.KeyUp(input::Key::W));
    CHECK(!navigation.IsKeyDown(input::Key::W));
    CHECK(navigation.KeyUp(input::Key::A));
    CHECK(!navigation.KeyUp(input::Key::A));
    CHECK(!navigation.KeyUp(input::Key::S));
    CHECK(!navigation.KeyUp(input::Key::Escape));
    // 직교에서는 화살표를 쓰지 않는다.
    navigation.SetViewportType(EditorViewportType::Top);
    CHECK(!navigation.KeyDown(input::Key::Down, {}));
    // 모두 놓기.
    navigation.ButtonDown(EditorViewportButton::Right);
    navigation.ReleaseAll();
    CHECK(!navigation.AnyButtonDown());
    CHECK(!navigation.IsKeyDown(input::Key::Up));
    CHECK(!navigation.IsKeyDown(input::Key::A));
}

TEST(EditorViewport_NavigationFlightPhysics) {
    // 한 Tick: 속도 = 앞 × 20000 × 0.1, 감쇠 0.75 → 500, 이동 50 cm.
    {
        EditorViewportNavigation navigation;
        navigation.ButtonDown(EditorViewportButton::Right);
        CHECK(navigation.KeyDown(input::Key::W, {}));
        CHECK(navigation.NeedsTick());
        CHECK(navigation.Tick(0.1, {}));
        const EditorViewportCamera& camera = navigation.Camera();
        CHECK(NearVec(camera.perspective.location,
                      Vec3d(0.0, 1024.0, 512.0) + DefaultForward * 50.0, 1.0e-6));
        // LookAt은 같은 거리로 앞에 있다.
        const Vec3d toLook = camera.perspective.lookAt - camera.perspective.location;
        CHECK(NearVec(toLook * (1.0 / toLook.Length()), DefaultForward));

        // 놓으면 속도가 줄어 멈추고 Tick이 필요 없어진다.
        navigation.ReleaseAll();
        bool stopped = false;
        for (int32 step = 0; step < 100; ++step) {
            (void)navigation.Tick(0.1, {});
            if (!navigation.NeedsTick()) {
                stopped = true;
                break;
            }
        }

        CHECK(stopped);
        CHECK(!navigation.Tick(0.1, {}));
    }

    // dt는 1초로 자른다.
    {
        EditorViewportNavigation clamped;
        EditorViewportNavigation reference;
        EditorViewportNavigation* const pair[] = {&clamped, &reference};
        for (EditorViewportNavigation* navigation : pair) {
            navigation->ButtonDown(EditorViewportButton::Right);
            (void)navigation->KeyDown(input::Key::D, {});
        }

        (void)clamped.Tick(5.0, {});
        (void)reference.Tick(1.0, {});
        CHECK(NearVec(clamped.Camera().perspective.location,
                      reference.Camera().perspective.location));
        CHECK(!(reference.Camera().perspective.location == Vec3d(0.0, 1024.0, 512.0)));
    }

    // 세계 위(E)는 회전과 무관하게 +Z, 로컬 위(R)는 카메라 위다. 속도를 곱한다.
    {
        EditorViewportNavigation navigation;
        REQUIRE(navigation.SetCameraSpeed(2.0f));
        navigation.ButtonDown(EditorViewportButton::Right);
        (void)navigation.KeyDown(input::Key::E, {});
        (void)navigation.Tick(0.1, {});
        CHECK(NearVec(navigation.Camera().perspective.location - Vec3d(0.0, 1024.0, 512.0),
                      Vec3d(0.0, 0.0, 100.0), 1.0e-6));
    }

    // 화살표는 단추 없이 움직이고, Shift + W는 움직이지 않는다.
    {
        EditorViewportNavigation arrows;
        (void)arrows.KeyDown(input::Key::Up, {});
        CHECK(arrows.Tick(0.1, {}));
        EditorViewportNavigation shifted;
        shifted.ButtonDown(EditorViewportButton::Right);
        (void)shifted.KeyDown(input::Key::W, Shift());
        CHECK(!shifted.Tick(0.1, Shift()));
        // Alt(orbit) 중에는 돌지 않는다. Alt + Shift는 orbit이 아니라 남은 속도로 계속 간다.
        EditorViewportNavigation orbit;
        (void)orbit.KeyDown(input::Key::Up, {});
        CHECK(!orbit.Tick(0.1, Alt()));
        CHECK(orbit.Tick(0.1, {}));
        CHECK(orbit.Tick(0.1, EditorViewportModifiers{.shift = true, .alt = true}));
        // 직교에서는 돌지 않는다.
        EditorViewportNavigation ortho;
        ortho.SetViewportType(EditorViewportType::Top);
        CHECK(!ortho.Tick(0.1, {}));
        CHECK(!ortho.NeedsTick());
    }
}

TEST(EditorViewport_NavigationFlightFov) {
    EditorViewportNavigation navigation;
    navigation.ButtonDown(EditorViewportButton::Right);
    (void)navigation.KeyDown(input::Key::Z, {});
    // 화각 속도 120 → 감쇠 0.75 → 30, 화각 += 3.
    CHECK(navigation.Tick(0.1, {}));
    CHECK(Near(navigation.Camera().fovDegrees, 93.0));
    for (int32 step = 0; step < 200; ++step) {
        (void)navigation.Tick(0.1, {});
    }

    CHECK(Near(navigation.Camera().fovDegrees, 170.0));
    // C는 좁힌다(아래 한계 5°).
    (void)navigation.KeyUp(input::Key::Z);
    (void)navigation.KeyDown(input::Key::C, {});
    for (int32 step = 0; step < 400; ++step) {
        (void)navigation.Tick(0.1, {});
    }

    CHECK(Near(navigation.Camera().fovDegrees, 5.0));

    // 단추를 놓으면 원래 화각(90°)으로 돌아간다.
    navigation.ReleaseAll();
    bool settled = false;
    for (int32 step = 0; step < 400; ++step) {
        (void)navigation.Tick(0.1, {});
        if (!navigation.NeedsTick()) {
            settled = true;
            break;
        }
    }

    CHECK(settled);
    CHECK(Near(navigation.Camera().fovDegrees, 90.0));
}

TEST(EditorViewport_NavigationFovRecoilStep) {
    // 한 Tick 뒤 놓으면: 화각 속도 30 → 감쇠로 7.5, 화각 93.75, 되돌림이 3.75를 빼 90이다.
    EditorViewportNavigation navigation;
    navigation.ButtonDown(EditorViewportButton::Right);
    (void)navigation.KeyDown(input::Key::Z, {});
    (void)navigation.Tick(0.1, {});
    navigation.ReleaseAll();
    CHECK(navigation.Tick(0.1, {}));
    CHECK(Near(navigation.Camera().fovDegrees, 90.0));
    // 다음 Tick이 붙이고 되돌림을 끝낸다.
    (void)navigation.Tick(0.1, {});
    CHECK(!navigation.NeedsTick());
}

// 바로 멈추면 남은 속도로 더 가지 않고, 비행하며 바꾼 화각은 돌아온다.
TEST(EditorViewport_NavigationStopFlight) {
    EditorViewportNavigation navigation;
    navigation.ButtonDown(EditorViewportButton::Right);
    (void)navigation.KeyDown(input::Key::W, {});
    (void)navigation.KeyDown(input::Key::Z, {});
    REQUIRE(navigation.Tick(0.1, {}));
    const Vec3d flown = navigation.Camera().perspective.location;
    CHECK(navigation.Camera().fovDegrees > 90.0);
    uint64 revision = navigation.Revision();
    navigation.StopFlight();
    CHECK(!navigation.AnyButtonDown() && !navigation.IsKeyDown(input::Key::W));
    CHECK(navigation.Camera().fovDegrees == 90.0 && navigation.Revision() == revision + 1);
    CHECK(!navigation.NeedsTick() && !navigation.Tick(0.1, {}));
    CHECK(navigation.Camera().perspective.location == flown);

    // 멈춰 있으면 무동작이다.
    revision = navigation.Revision();
    navigation.StopFlight();
    CHECK(navigation.Revision() == revision);
}

TEST(EditorViewport_NavigationCameraAndSettings) {
    EditorViewportNavigation navigation;
    (void)navigation.TakeCut();
    const uint64 revision = navigation.Revision();
    // 같은 보기 종류는 아무 일도 없다.
    navigation.SetViewportType(EditorViewportType::Perspective);
    CHECK(navigation.Revision() == revision);
    CHECK(!navigation.TakeCut());
    navigation.SetViewportType(EditorViewportType::Bottom);
    CHECK(navigation.Revision() != revision);
    CHECK(navigation.TakeCut());

    // SetCamera는 범위로 자르고 cut이다.
    EditorViewportCamera camera;
    camera.orthoZoom = 1.0;
    camera.fovDegrees = 400.0;
    camera.perspective.rotation.pitch = 95.0;
    REQUIRE(navigation.SetCamera(camera));
    CHECK(Near(navigation.Camera().orthoZoom, 250.0));
    CHECK(Near(navigation.Camera().fovDegrees, 170.0));
    CHECK(Near(navigation.Camera().perspective.rotation.pitch, PitchLimit));
    CHECK(navigation.TakeCut());

    // 유한하지 않은 값은 InvalidArgument이고 카메라·cut·판이 그대로다.
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const uint64 before = navigation.Revision();
    EditorViewportCamera broken = navigation.Camera();
    broken.ortho.lookAt.x = nan;
    const Result<void> rejected = navigation.SetCamera(broken);
    CHECK(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    broken = navigation.Camera();
    broken.fovDegrees = nan;
    CHECK(!navigation.SetCamera(broken));
    broken = navigation.Camera();
    broken.perspective.rotation.yaw = nan;
    CHECK(!navigation.SetCamera(broken));
    CHECK(navigation.Revision() == before);
    CHECK(!navigation.TakeCut());
    CHECK(Near(navigation.Camera().fovDegrees, 170.0));

    // 속도·휠 단계 범위다.
    CHECK(!navigation.SetCameraSpeed(platform::PlatformMath::QuietNaN<float>()));
    CHECK(navigation.SetCameraSpeed(1.0e9f));
    CHECK(navigation.CameraSpeed() == 10000.0f);
    CHECK(navigation.SetCameraSpeed(0.0f));
    CHECK(navigation.CameraSpeed() == 0.00001f);
    CHECK(!navigation.SetMouseScrollCameraSpeed(0));
    CHECK(!navigation.SetMouseScrollCameraSpeed(9));
    CHECK(navigation.MouseScrollCameraSpeed() == 5);
}

} // namespace editor_viewport_navigation_tests_file
