#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/EditorViewportViewFill.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 편집 viewport 요소 시험이다(Docs/Design/RocksStrata 37.11절 6·7): 배치 물리 크기, Realtime과
// 프레임 타이머(원근 켜짐·직교 꺼짐·끌 때 알림·같은 값 무시), 원근 오른쪽 끌기
// 회전(포커스·capture·첫 이동에 커서 잠금·놓으면 풀림), 직교 잡아 끌기(위치 차 — 잠그지 않음), 휠
// 당기기, 비행 키와 타이머 진행, capture·포커스 상실 때 모두 놓기, 장면 렌더 없을 때 view 거절.

using namespace rocks;

namespace editor_viewport_view_tests_file {

using editor::EditorViewportButton;
using editor::EditorViewportType;
using editor::EditorViewportView;

namespace {

constexpr Vec2 ViewTestViewport{320.0f, 240.0f};
constexpr Vec2 ViewTestCenter{160.0f, 120.0f};
constexpr double ViewTolerance = 1.0e-6;
// 기본 원근 카메라의 앞 방향이다(pitch −15, yaw −90).
const Vec3d ViewDefaultForward(0.0, -0.96592582628906831, -0.25881904510252074);

bool Near(double a, double b) noexcept {
    return math::Abs(a - b) <= ViewTolerance;
}

bool NearVec(const Vec3d& a, const Vec3d& b) noexcept {
    return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z);
}

// viewport 하나를 Overlay 루트에 두고 주입 시계로 프레임을 돌리는 시험대다(장면 렌더 없음).
struct ViewportBench {
    explicit ViewportBench(EditorViewportType type) noexcept : app(allocator) {
        ok = Make(type);
    }

    ~ViewportBench() noexcept {
        app.SetRoot({});
    }

    bool Make(EditorViewportType type) noexcept {
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, nullptr, type);
        if (!root || !made || !root.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        host = root.Value();
        app.SetClock(clock.Function());
        app.SetRoot(host);
        return Frame();
    }

    bool Frame(double seconds = 0.0) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(ViewTestViewport, {}), 1));
    }

    bool Pointer(ui::PointerEventType type, Vec2 position, input::MouseButton button) noexcept {
        ui::PointerEvent event{type, position};
        event.button = button;
        const Result<bool> routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    bool MoveBy(Vec2 position, Vec2 delta) noexcept {
        ui::PointerEvent event{ui::PointerEventType::Move, position};
        event.hasDelta = true;
        event.delta = delta;
        const Result<bool> routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    bool Key(input::Key key, bool down) noexcept {
        const input::InputEvent event =
            down ? input::InputEvent::KeyDown(key) : input::InputEvent::KeyUp(key);
        const Result<bool> routed = app.RouteKey(0, event);
        return routed && routed.Value();
    }

    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> host;
    SharedPtr<EditorViewportView> view;
    bool ok = false;
};

} // namespace

TEST(EditorViewport_ViewArrangeAndRealtime) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(view.PixelSize() == IntVec2(320, 240));
    // 장면 렌더가 없으면 타깃을 만들지 않고 view도 내지 않는다.
    CHECK(view.RenderTarget().IsNull());
    render::ViewDesc desc;
    CHECK(!view.FillView(desc, render::ViewId{SlotHandle{1, 1}}, true));
    CHECK(view.FrameIndex() == 0u);

    // 원근은 Realtime으로 시작해 프레임 타이머를 건다.
    CHECK(view.IsRealtime());
    CHECK(view.HasFrameTimer());

    int32 notices = 0;
    bool last = true;
    view.SetOnRealtimeChanged(
        EditorViewportView::RealtimeChangedHandler::CreateLambda([&](bool realtime) noexcept {
            ++notices;
            last = realtime;
        }));
    view.SetRealtime(false);
    CHECK(notices == 1);
    CHECK(!last);
    CHECK(!view.IsRealtime());
    CHECK(!view.HasFrameTimer());
    // 같은 값은 알리지 않는다.
    view.SetRealtime(false);
    CHECK(notices == 1);
    view.SetRealtime(true);
    CHECK(notices == 2);
    CHECK(last);
    CHECK(view.HasFrameTimer());
    REQUIRE(bench.Frame(0.016));
    CHECK(view.HasFrameTimer());
}

TEST(EditorViewport_ViewOrthoStartsIdle) {
    ViewportBench bench(EditorViewportType::Top);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(view.PixelSize() == IntVec2(320, 240));
    CHECK(view.Navigation().Camera().type == EditorViewportType::Top);
    // 직교는 Realtime이 꺼진 채 시작하고 움직일 것이 없으면 타이머가 없다.
    CHECK(!view.IsRealtime());
    CHECK(!view.HasFrameTimer());
}

TEST(EditorViewport_ViewPerspectiveDrag) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;

    // 오른쪽 누름: 포커스·capture를 잡는다. 커서는 아직 잠그지 않는다(UE — 움직여야 숨긴다).
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.app.GetFocus(0).Get() == &view);
    CHECK(bench.app.HasMouseCapture(view, 0, 0));
    CHECK(!bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));
    CHECK(view.Navigation().IsButtonDown(EditorViewportButton::Right));

    // 처음 이동은 위치 차로 오고 커서를 잠근다 — 오른쪽 10은 yaw +2°다.
    const Vec2 moved = ViewTestCenter + Vec2(10.0f, 0.0f);
    CHECK(bench.Pointer(ui::PointerEventType::Move, moved, input::MouseButton::Right));
    CHECK(Near(view.Navigation().Camera().perspective.rotation.yaw, -88.0));
    CHECK(bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));

    // 잠긴 커서는 차이로 온다.
    CHECK(bench.MoveBy(moved, Vec2(10.0f, 0.0f)));
    CHECK(Near(view.Navigation().Camera().perspective.rotation.yaw, -86.0));

    // 놓으면 capture와 잠금을 푼다.
    CHECK(bench.Pointer(ui::PointerEventType::Up, moved, input::MouseButton::Right));
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(!bench.app.HasMouseCapture(view, 0, 0));
    CHECK(!bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));
}

TEST(EditorViewport_ViewOrthoDrag) {
    ViewportBench bench(EditorViewportType::Top);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    // 직교는 커서를 잠그지 않는다 — 내용이 포인터를 따라간다.
    CHECK(!bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));
    // 차이 없는 이동은 위치 차를 쓴다. Top의 오른쪽은 −Y라 잡아 끌면 +Y로 간다.
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(10.0f, 0.0f),
                        input::MouseButton::Right));
    const double unitsPerPixel = 10000.0 / 7500.0;
    CHECK(
        NearVec(view.Navigation().Camera().ortho.location, Vec3d(0.0, 10.0 * unitsPerPixel, 0.0)));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter + Vec2(10.0f, 0.0f),
                        input::MouseButton::Right));
}

TEST(EditorViewport_ViewWheel) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    ui::PointerEvent wheel{ui::PointerEventType::Wheel, ViewTestCenter};
    wheel.wheel = 1.0f;
    const Result<bool> routed = bench.app.RoutePointer(wheel);
    REQUIRE(routed);
    CHECK(routed.Value());
    // 휠 한 칸은 앞으로 96 cm다(속도 단계 5).
    CHECK(NearVec(view.Navigation().Camera().perspective.location,
                  Vec3d(0.0, 1024.0, 512.0) + ViewDefaultForward * 96.0));
}

TEST(EditorViewport_ViewFlightKeys) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    view.SetRealtime(false);
    CHECK(!view.HasFrameTimer());

    // 오른쪽을 누른 채 W는 비행 키다.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Key(input::Key::W, true));
    CHECK(view.Navigation().IsKeyDown(input::Key::W));
    // 비행 중에는 Realtime이 꺼져도 타이머가 돈다.
    CHECK(view.HasFrameTimer());
    const Vec3d before = view.Navigation().Camera().perspective.location;
    REQUIRE(bench.Frame(0.1));
    const Vec3d after = view.Navigation().Camera().perspective.location;
    CHECK(Dot(after - before, ViewDefaultForward) > 0.0);

    // capture를 잃으면 모두 놓는다. 남은 속도가 멈출 때까지 타이머가 돈다.
    bench.app.ReleasePointerCaptures(view);
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(!view.Navigation().IsKeyDown(input::Key::W));
    for (int32 frame = 0; frame < 200 && view.HasFrameTimer(); ++frame) {
        REQUIRE(bench.Frame(0.1));
    }

    CHECK(!view.HasFrameTimer());
    CHECK(!view.Navigation().NeedsTick());

    // 포커스를 잃어도 모두 놓는다.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Key(input::Key::A, true));
    view.OnFocusLost(0);
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(!view.Navigation().IsKeyDown(input::Key::A));
}

TEST(EditorViewport_ViewIgnoresKeysWithoutFlight) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    REQUIRE(bench.app.SetFocus(0, view));
    view.SetRealtime(false);
    // 단추를 누르지 않았으면 비행 키는 처리하지 않는다(부모 단축키로 간다). 눌림은 기억하지만
    // (UE KeyState) 프레임을 깨우지 않고, 놓기도 처리하지 않는다.
    CHECK(!bench.Key(input::Key::W, true));
    CHECK(view.Navigation().IsKeyDown(input::Key::W));
    CHECK(!view.HasFrameTimer());
    CHECK(!bench.Key(input::Key::W, false));
    CHECK(!view.Navigation().IsKeyDown(input::Key::W));
}

TEST(EditorViewport_ViewReleaseKeepsKeys) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    view.SetRealtime(false);

    // 마지막 단추를 놓아 capture가 풀려도(capture 상실 알림) 눌린 화살표는 그대로다.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Key(input::Key::Up, true));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(!bench.app.HasMouseCapture(view, 0, 0));
    CHECK(view.Navigation().IsKeyDown(input::Key::Up));
    CHECK(view.HasFrameTimer());
    CHECK(bench.Key(input::Key::Up, false));
    CHECK(!view.Navigation().IsKeyDown(input::Key::Up));
}

TEST(EditorViewport_ViewTypeAndMode) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    int32 changes = 0;
    view.SetOnViewChanged(
        EditorViewportView::ViewChangedHandler::CreateLambda([&]() noexcept { ++changes; }));

    // 보기 모드는 원근·직교가 따로 기억한다(기본 둘 다 Lit).
    CHECK(view.ViewMode() == render::RenderViewMode::Lit);
    REQUIRE(view.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(changes == 1);
    REQUIRE(view.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(changes == 1);
    CHECK(!view.SetViewMode(static_cast<render::RenderViewMode>(render::LastRenderViewMode + 1)));
    CHECK(view.ViewMode() == render::RenderViewMode::Wireframe);

    // 보기 종류를 바꾸면 cut이고 Realtime은 그대로다.
    (void)view.Navigation().TakeCut();
    view.SetViewportType(EditorViewportType::Top);
    CHECK(changes == 2);
    CHECK(view.ViewportType() == EditorViewportType::Top);
    CHECK(view.Navigation().TakeCut());
    CHECK(view.IsRealtime());
    CHECK(view.ViewMode() == render::RenderViewMode::Lit);
    REQUIRE(view.SetViewMode(render::RenderViewMode::Unlit));
    CHECK(changes == 3);
    view.SetViewportType(EditorViewportType::Top);
    CHECK(changes == 3);
    view.SetViewportType(EditorViewportType::Perspective);
    CHECK(view.ViewMode() == render::RenderViewMode::Wireframe);
    CHECK(changes == 4);

    // Realtime도 알린다.
    view.SetRealtime(false);
    CHECK(changes == 5);
}

TEST(EditorViewport_ViewFrameAndFov) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    (void)view.Navigation().TakeCut();

    // 320 × 240에서 |extent| = 50 → 반경 50 × 4/3, 화각 90°라 거리 = 반경 × 여백(37.15절 4)이다.
    const Vec3d center(100.0, 200.0, 300.0);
    REQUIRE(view.FrameBox(center, Vec3d(30.0, 40.0, 0.0)));
    const editor::EditorViewportCamera& camera = view.Navigation().Camera();
    CHECK(NearVec(camera.perspective.lookAt, center));
    CHECK(NearVec(camera.perspective.location,
                  center - ViewDefaultForward *
                               (50.0 * 320.0 / 240.0 * editor::EditorViewportFocusPadding)));
    CHECK(view.Navigation().TakeCut());

    // 유한하지 않으면 거부하고 카메라는 그대로다.
    const Vec3d location = camera.perspective.location;
    CHECK(!view.FrameBox(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0),
                         Vec3d(1.0, 1.0, 1.0)));
    CHECK(NearVec(view.Navigation().Camera().perspective.location, location));

    // 화각만 바꾸고 cut이 아니다. 범위로 자른다.
    REQUIRE(view.SetFieldOfView(60.0));
    CHECK(Near(view.Navigation().Camera().fovDegrees, 60.0));
    CHECK(!view.Navigation().TakeCut());
    REQUIRE(view.SetFieldOfView(500.0));
    CHECK(Near(view.Navigation().Camera().fovDegrees, 170.0));
    CHECK(!view.SetFieldOfView(platform::PlatformMath::QuietNaN<double>()));
    CHECK(Near(view.Navigation().Camera().fovDegrees, 170.0));
}

// 요소의 조작이 다시 그리기 바뀜을 센다(37.13절 4 — Realtime이 꺼진 viewport가 바뀔 때만 view를
// 낸다): Realtime·보기 종류·보기 모드·Frame·RequestRedraw는 바뀜 하나, 같은 값·거부된 값은 세지
// 않는다, 화각·카메라는 조작 revision이다. Realtime이면 늘 다시 그린다.
TEST(EditorViewport_ViewRedrawMarks) {
    ViewportBench bench(EditorViewportType::Top);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(!view.IsRealtime());
    // 처음 그리기 몫이 있다(그린 적이 없다).
    CHECK(view.NeedsRedraw());

    uint64 changes = view.RedrawChanges();
    view.RequestRedraw();
    CHECK(view.RedrawChanges() == changes + 1);

    changes = view.RedrawChanges();
    REQUIRE(view.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(view.RedrawChanges() == changes + 1);
    REQUIRE(view.SetViewMode(render::RenderViewMode::Wireframe));
    CHECK(!view.SetViewMode(static_cast<render::RenderViewMode>(render::LastRenderViewMode + 1)));
    CHECK(view.RedrawChanges() == changes + 1);

    changes = view.RedrawChanges();
    view.SetViewportType(EditorViewportType::Front);
    CHECK(view.RedrawChanges() == changes + 1);
    view.SetViewportType(EditorViewportType::Front);
    CHECK(view.RedrawChanges() == changes + 1);

    changes = view.RedrawChanges();
    REQUIRE(view.FrameBox(Vec3d(0.0, 0.0, 0.0), Vec3d(30.0, 40.0, 50.0)));
    CHECK(view.RedrawChanges() == changes + 1);
    CHECK(!view.FrameBox(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0),
                         Vec3d(1.0, 1.0, 1.0)));
    CHECK(view.RedrawChanges() == changes + 1);

    // 화각은 원근 카메라 값이라 조작 revision이 바뀐다.
    view.SetViewportType(EditorViewportType::Perspective);
    const uint64 revision = view.Navigation().Revision();
    REQUIRE(view.SetFieldOfView(60.0));
    CHECK(view.Navigation().Revision() != revision);

    // Realtime이 바뀌면 센다. 켜져 있는 동안은 늘 다시 그린다.
    view.SetRealtime(false);
    changes = view.RedrawChanges();
    view.SetRealtime(true);
    CHECK(view.RedrawChanges() == changes + 1);
    CHECK(view.NeedsRedraw());
    view.SetRealtime(true);
    CHECK(view.RedrawChanges() == changes + 1);
}

} // namespace editor_viewport_view_tests_file
