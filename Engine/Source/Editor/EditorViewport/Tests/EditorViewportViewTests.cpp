#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorViewport/EditorViewportCommandIds.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/EditorViewportViewCommands.h>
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

    bool Pointer(ui::PointerEventType type, Vec2 position, input::MouseButton button,
                 uint8 clickCount = 1) noexcept {
        ui::PointerEvent event{type, position};
        event.button = button;
        event.clickCount = clickCount;
        const Result<bool> routed = app.RoutePointer(event);
        return routed && routed.Value();
    }

    // 수정키 눌림을 Application에 알린다(처리 여부와 무관하게 수정키 상태가 바뀐다).
    bool Modifier(input::Key key, bool down) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }

    bool Wheel(Vec2 position, float notches) noexcept {
        ui::PointerEvent event{ui::PointerEventType::Wheel, position};
        event.wheel = notches;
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

    bool Repeat(input::Key key) noexcept {
        const Result<bool> routed = app.RouteKey(0, input::InputEvent::KeyDown(key, true));
        return routed && routed.Value();
    }

    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> host;
    SharedPtr<EditorViewportView> view;
    bool ok = false;
};

// 클릭·사각형 hook 기록이다(42.9절 2). takeLeft면 왼쪽 누름을 받는다(gizmo 흉내). takeOther면
// 다른 단추를 받는다(미리보기 조명 끌기 흉내).
struct RecordingInteraction final : public editor::EditorViewportInteraction {
    bool OnPress(const editor::EditorViewportPointer& pointer) noexcept override {
        lastClickCount = pointer.clickCount;
        return pointer.button == EditorViewportButton::Left ? takeLeft : takeOther;
    }

    void OnDrag(const editor::EditorViewportPointer&) noexcept override {
        ++drags;
    }

    void OnRelease(const editor::EditorViewportPointer&) noexcept override {
        ++ups;
    }

    void OnPressLost() noexcept override {
        ++losses;
    }
    void OnHover(const Optional<editor::EditorViewportPointer>&) noexcept override {
    }

    void OnClick(const editor::EditorViewportClick& click) noexcept override {
        ++clicks;
        lastClick = click;
    }

    void OnMarquee(const editor::EditorViewportMarquee& marquee) noexcept override {
        ++marquees;
        lastMarquee = marquee;
    }

    bool takeLeft = false;
    bool takeOther = false;
    int32 drags = 0;
    int32 ups = 0;
    int32 losses = 0;
    int32 clicks = 0;
    int32 marquees = 0;
    uint32 lastClickCount = 0;
    editor::EditorViewportClick lastClick{};
    editor::EditorViewportMarquee lastMarquee{};
};

} // namespace

// 노출 덮어쓰기(렌더러 51.4.6절 PP1f5): 바뀔 때만 다시 그리고, 범위 밖·유한하지 않은 값은
// 거부하며 앞 값을 둔다.
TEST(EditorViewport_ViewExposure) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(view.Exposure() == editor::EditorViewportExposure{});
    const uint64 before = view.RedrawChanges();
    REQUIRE(view.SetExposure({.fixed = true, .ev100 = 4.0f}));
    CHECK(view.RedrawChanges() == before + 1);
    REQUIRE(view.SetExposure({.fixed = true, .ev100 = 4.0f}));
    CHECK(view.RedrawChanges() == before + 1);

    constexpr float invalid[] = {editor::EditorViewportMinFixedEv100 - 0.5f,
                                 editor::EditorViewportMaxFixedEv100 + 0.5f,
                                 platform::PlatformMath::QuietNaN<float>()};
    for (const float ev100 : invalid) {
        auto rejected = view.SetExposure({.fixed = true, .ev100 = ev100});
        CHECK(!rejected);
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(view.Exposure().ev100 == 4.0f);
    CHECK(view.RedrawChanges() == before + 1);
}

// 볼륨 표본 표시는 바뀔 때만 다시 그리고 알린다(Docs/Design/Ignis 14.19.7절).
TEST(EditorViewport_ViewVolumeLightmapSamples) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(!view.IsVolumeLightmapSamplesVisible());
    int32 told = 0;
    view.SetOnShowOptionChanged(
        EditorViewportView::ShowOptionChangedHandler::CreateLambda([&told]() noexcept { ++told; }));
    const uint64 before = view.RedrawChanges();
    view.SetVolumeLightmapSamplesVisible(false);
    CHECK(told == 0 && view.RedrawChanges() == before);
    view.SetVolumeLightmapSamplesVisible(true);
    CHECK(view.IsVolumeLightmapSamplesVisible());
    CHECK(told == 1 && view.RedrawChanges() == before + 1);
    view.SetOnShowOptionChanged({});
    view.SetVolumeLightmapSamplesVisible(false);
    CHECK(told == 1);

    // Use Defaults는 이 표시도 끈다(UE — 모든 show flag를 되돌린다).
    view.SetVolumeLightmapSamplesVisible(true);
    view.UseDefaultShowFlags();
    CHECK(!view.IsVolumeLightmapSamplesVisible());
}

// 가상 텍스처에만 그리는 물체의 표시도 바뀔 때만 다시 그리고 알리며, 기본은 끔이다(Docs/Design/
// VirtualTexture 9.1.5절).
TEST(EditorViewport_ViewVirtualTexturePrimitives) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(!view.IsVirtualTexturePrimitivesVisible());
    int32 told = 0;
    view.SetOnShowOptionChanged(
        EditorViewportView::ShowOptionChangedHandler::CreateLambda([&told]() noexcept { ++told; }));
    const uint64 before = view.RedrawChanges();
    view.SetVirtualTexturePrimitivesVisible(false);
    CHECK(told == 0 && view.RedrawChanges() == before);
    view.SetVirtualTexturePrimitivesVisible(true);
    CHECK(view.IsVirtualTexturePrimitivesVisible());
    CHECK(!view.IsVolumeLightmapSamplesVisible());
    CHECK(told == 1 && view.RedrawChanges() == before + 1);

    view.UseDefaultShowFlags();
    CHECK(!view.IsVirtualTexturePrimitivesVisible());
    CHECK(told == 2);
}

TEST(EditorViewport_ViewArrangeAndRealtime) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    CHECK(view.PixelSize() == IntVec2(320, 240));
    // 장면 렌더가 없으면 타깃을 만들지 않고 view도 내지 않는다.
    CHECK(view.RenderTarget().IsNull());
    CHECK(view.ShownTarget() == ui::NoUiTexture);
    view.NotifySceneFrame();
    CHECK(view.ShownTarget() == ui::NoUiTexture);
    view.DropSceneImage();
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

// 조종을 놓은 동안의 Realtime이다(Docs/Design/RocksStrata 54.5절 2): 고른 값과 저장은 그대로이고,
// 덮어쓴 값이 풀리면 고른 값으로 돌아간다. 그동안 Realtime 명령은 꺼진다.
TEST(EditorViewport_RealtimeOverrideKeepsTheChoice) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    view.SetRealtime(false);
    int32 saved = 0;
    int32 changed = 0;
    view.SetOnRealtimeChanged(
        EditorViewportView::RealtimeChangedHandler::CreateLambda([&](bool) noexcept { ++saved; }));
    view.SetOnViewChanged(
        EditorViewportView::ViewChangedHandler::CreateLambda([&]() noexcept { ++changed; }));

    view.SetRealtimeOverride(true);
    CHECK(view.IsRealtime() && !view.ChosenRealtime() && view.HasRealtimeOverride());
    CHECK(view.HasFrameTimer() && view.NeedsRedraw());
    CHECK(saved == 0 && changed == 1);
    // 같은 값은 알리지 않는다.
    view.SetRealtimeOverride(true);
    CHECK(changed == 1);

    ui::CommandSet set(bench.allocator);
    REQUIRE(editor::DefineEditorViewportCommands(set));
    ui::BindingManager bindings(bench.allocator);
    ui::CommandList list(bench.allocator, set, bindings);
    REQUIRE(editor::MapEditorViewportViewCommands(list, view));
    CHECK(!list.IsEnabled(editor::EditorViewportToggleRealtimeCommand));
    CHECK(list.IsChecked(editor::EditorViewportToggleRealtimeCommand));

    view.SetRealtimeOverride({});
    CHECK(!view.IsRealtime() && !view.HasRealtimeOverride() && !view.HasFrameTimer());
    CHECK(saved == 0 && changed == 2);
    CHECK(list.IsEnabled(editor::EditorViewportToggleRealtimeCommand));
}

// 카메라를 통째로 바꾸면 보기 종류까지 따라가고 다시 그린다. 쓸 수 없는 값은 카메라를 두고
// 거부한다.
TEST(EditorViewport_SetCameraMovesTheWholeView) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    int32 changed = 0;
    view.SetOnViewChanged(
        EditorViewportView::ViewChangedHandler::CreateLambda([&]() noexcept { ++changed; }));
    editor::EditorViewportCamera camera = view.Navigation().Camera();
    camera.perspective.location = Vec3d(10.0, 20.0, 30.0);
    const uint64 before = view.RedrawChanges();
    REQUIRE(view.SetCamera(camera));
    CHECK(view.Navigation().Camera().perspective.location == Vec3d(10.0, 20.0, 30.0));
    CHECK(view.RedrawChanges() == before + 1 && changed == 0);
    camera.type = EditorViewportType::Top;
    REQUIRE(view.SetCamera(camera));
    CHECK(view.ViewportType() == EditorViewportType::Top && changed == 1);

    camera.ortho.location.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(view.SetCamera(camera).Error() == ErrorCode::InvalidArgument);
    CHECK(view.Navigation().Camera().ortho.location == Vec3d());
}

TEST(EditorViewport_StopInputEndsTheFlight) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    view.SetRealtime(false);
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::W)));
    const Vec3d start = view.Navigation().Camera().perspective.location;
    REQUIRE(bench.Frame(0.1));
    REQUIRE(bench.Frame(0.1));
    const Vec3d flown = view.Navigation().Camera().perspective.location;
    CHECK(flown != start);

    // 누른 채 놓으면 카메라가 그 자리에 멈춘다. 초점은 남는다.
    view.StopInput();
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(!bench.app.HasMouseCapture(view, 0, 0));
    CHECK(bench.app.GetFocus(0).Get() == &view);
    CHECK(!view.HasFrameTimer());
    REQUIRE(bench.Frame(0.1));
    REQUIRE(bench.Frame(0.1));
    CHECK(view.Navigation().Camera().perspective.location == flown);

    // 아무것도 받고 있지 않으면 무동작이다.
    view.StopInput();
    CHECK(view.Navigation().Camera().perspective.location == flown);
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

// 카메라 바뀜 알림이다(37.19절 — 겹친 요소가 같은 프레임의 배치에서 따라간다): 입력, 프레임 타이머,
// 화각, 보기 종류마다 한 번이고, 카메라가 그대로면 알리지 않는다.
TEST(EditorViewport_ViewReportsCameraChanges) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    uint32 count = 0;
    uint64 seen = 0;
    view.SetOnCameraChanged(
        EditorViewportView::ViewChangedHandler::CreateLambda([&count, &seen, &view]() noexcept {
            ++count;
            seen = view.Navigation().Revision();
        }));

    // 그리기만 하거나 다른 표시를 바꾸면 알리지 않는다.
    REQUIRE(bench.Frame(0.1));
    view.RequestRedraw();
    view.SetGridVisible(!view.IsGridVisible());
    CHECK(count == 0);

    REQUIRE(view.SetFieldOfView(60.0));
    CHECK(count == 1);
    CHECK(seen == view.Navigation().Revision());

    // 비행은 프레임 타이머가 카메라를 옮긴다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    REQUIRE(bench.Key(input::Key::W, true));
    const uint32 before = count;
    REQUIRE(bench.Frame(0.1));
    CHECK(count == before + 1);
    CHECK(seen == view.Navigation().Revision());
    REQUIRE(bench.Key(input::Key::W, false));
    (void)bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right);

    const uint32 flown = count;
    view.SetViewportType(EditorViewportType::Top);
    CHECK(count == flown + 1);
    view.SetOnCameraChanged({});
    view.SetViewportType(EditorViewportType::Perspective);
    CHECK(count == flown + 1);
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

// 시각화는 보기 모드 하나처럼 고른다: 원근·직교가 따로 기억하고, 보기 모드를 고르면 꺼진다.
TEST(EditorViewport_ViewVisualization) {
    using editor::EditorViewportVisualization;
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    int32 changes = 0;
    view.SetOnViewChanged(
        EditorViewportView::ViewChangedHandler::CreateLambda([&]() noexcept { ++changes; }));
    const auto clusters = EditorViewportVisualization::Of(render::PolyteVisualization::Clusters);
    CHECK(view.Visualization().IsNone());
    REQUIRE(view.SetViewMode(render::RenderViewMode::Wireframe));
    const uint64 redraws = view.RedrawChanges();
    REQUIRE(view.SetVisualization(clusters));
    CHECK(view.Visualization() == clusters && view.ViewMode() == render::RenderViewMode::Lit);
    CHECK(changes == 2 && view.RedrawChanges() == redraws + 1);
    REQUIRE(view.SetVisualization(clusters));
    CHECK(changes == 2 && view.RedrawChanges() == redraws + 1);

    // 메뉴에 없는 값은 받지 않는다.
    CHECK(!view.SetVisualization(
        {clusters.kind, static_cast<uint8>(render::LastPolyteVisualization + 1)}));
    CHECK(!view.SetVisualization({editor::EditorViewportVisualizationKind::None, 1}));
    CHECK(view.Visualization() == clusters);

    view.SetViewportType(EditorViewportType::Top);
    CHECK(view.Visualization().IsNone());
    view.SetViewportType(EditorViewportType::Perspective);
    CHECK(view.Visualization() == clusters && changes == 4);

    // 이미 Lit이어도 Lit을 고르면 시각화가 꺼진다. 없음을 주면 보기 모드는 그대로다.
    REQUIRE(view.SetViewMode(render::RenderViewMode::Lit));
    CHECK(view.Visualization().IsNone() && changes == 5);
    REQUIRE(view.SetVisualization(clusters));
    REQUIRE(view.SetVisualization({}));
    CHECK(view.Visualization().IsNone() && changes == 7);
    CHECK(view.ViewMode() == render::RenderViewMode::Lit);
}

// 포인터 아래 픽셀을 보이는 시각화만 포인터가 다른 픽셀로 갈 때 다시 그린다.
TEST(EditorViewport_PropertiesFollowThePointer) {
    using editor::EditorViewportVisualization;
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    const auto move = [&](Vec2 position) noexcept {
        (void)bench.Pointer(ui::PointerEventType::Move, position, input::MouseButton::Left);
        return view.RedrawChanges();
    };
    const uint64 before = view.RedrawChanges();
    CHECK(move(Vec2(10.0f, 10.0f)) == before);
    REQUIRE(view.SetVisualization(
        EditorViewportVisualization::Of(render::LayeredVisualization::Properties)));
    CHECK(view.RedrawChanges() == before + 1);
    CHECK(move(Vec2(20.0f, 10.0f)) == before + 2);
    CHECK(move(Vec2(20.25f, 10.25f)) == before + 2);
    REQUIRE(view.SetVisualization(
        EditorViewportVisualization::Of(render::LayeredVisualization::ClosureCount)));
    CHECK(move(Vec2(40.0f, 40.0f)) == before + 3);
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

    // 보이지 않는 동안은 그리지 않고, 다시 보이면 그린다(43.4.4절 6).
    view.SetVisibility(ui::Visibility::Hidden);
    CHECK(!view.NeedsRedraw());
    view.SetRealtime(false);
    view.RequestRedraw();
    CHECK(!view.NeedsRedraw());
    view.SetVisibility(ui::Visibility::Visible);
    CHECK(view.NeedsRedraw());
}

// 끌기 문턱(42.9절 1·2 — UE DragDistanceThreshold 2): 문턱 안 움직임은 카메라를 움직이지 않고
// 커서도 잠그지 않으며 뗌은 클릭이다. 넘는 걸음에서 쌓인 움직임을 한 번에 주고 그 누름은 클릭이
// 아니다.
TEST(EditorViewport_ViewClickThreshold) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    RecordingInteraction hook;
    view.SetInteraction(&hook);

    const Vec2 near = ViewTestCenter + Vec2(1.0f, 1.0f);
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Pointer(ui::PointerEventType::Move, near, input::MouseButton::Right));
    CHECK(Near(view.Navigation().Camera().perspective.rotation.yaw, -90.0));
    CHECK(!bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));
    CHECK(bench.Pointer(ui::PointerEventType::Up, near, input::MouseButton::Right));
    CHECK(hook.clicks == 1);
    CHECK(hook.lastClick.button == EditorViewportButton::Right);
    CHECK(!hook.lastClick.doubleClick);
    CHECK(Near(hook.lastClick.pointer.pixel.x, 161.0));
    CHECK(Near(hook.lastClick.pointer.pixel.y, 121.0));

    // 1 다음 3(합 3 > 2)에서 끌기가 되어 쌓인 3 px을 한 번에 준다 — yaw +0.6°.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(1.0f, 0.0f),
                        input::MouseButton::Right));
    CHECK(Near(view.Navigation().Camera().perspective.rotation.yaw, -90.0));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(3.0f, 0.0f),
                        input::MouseButton::Right));
    CHECK(Near(view.Navigation().Camera().perspective.rotation.yaw, -89.4));
    CHECK(bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));
    // 되돌아와 뗀 자리가 누른 자리와 같아도 끌기였다(잠긴 커서 차이의 합으로 잰다).
    CHECK(bench.MoveBy(ViewTestCenter, Vec2(-3.0f, 0.0f)));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.clicks == 1);
}

// 클릭 규칙(42.9절 2): 왼쪽·오른쪽만, 왼쪽 더블클릭, 가운데·휠·다른 단추가 낀 누름·hook이 받은
// 누름은 클릭이 아니다.
TEST(EditorViewport_ViewClickRules) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    RecordingInteraction hook;
    view.SetInteraction(&hook);

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.clicks == 1);
    CHECK(hook.lastClick.button == EditorViewportButton::Left);
    CHECK(!hook.lastClick.doubleClick && hook.lastClickCount == 1);

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left, 2));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.clicks == 2);
    CHECK(hook.lastClick.doubleClick && hook.lastClickCount == 2);

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Middle));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Middle));
    CHECK(hook.clicks == 2);

    // 문턱 전 휠은 카메라를 움직이므로 클릭이 아니다.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Wheel(ViewTestCenter, 1.0f));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.clicks == 2);

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.clicks == 2);
    CHECK(!view.Navigation().AnyButtonDown());

    hook.takeLeft = true;
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.clicks == 2);
    view.SetInteraction(nullptr);
}

// hook이 받은 오른쪽·가운데 누름은 뗄 때까지 hook 몫이다: 카메라가 움직이지 않고, 다른 단추를 떼도
// 끝나지 않고, 포인터를 잃으면 잃음이다. 받지 않으면 카메라 조작이다.
TEST(EditorViewport_ViewHookTakesOtherButtons) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    RecordingInteraction hook;
    hook.takeOther = true;
    view.SetInteraction(&hook);
    const uint64 revision = view.Navigation().Revision();
    const Vec2 moved = ViewTestCenter + Vec2(20.0f, 0.0f);
    int32 taken = 0;
    for (const input::MouseButton button :
         {input::MouseButton::Right, input::MouseButton::Middle}) {
        ++taken;
        CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, button));
        CHECK(!view.Navigation().AnyButtonDown());
        CHECK(bench.Pointer(ui::PointerEventType::Move, moved, button));
        CHECK(bench.Pointer(ui::PointerEventType::Down, moved, input::MouseButton::Left));
        CHECK(bench.Pointer(ui::PointerEventType::Up, moved, input::MouseButton::Left));
        CHECK(hook.ups == taken - 1);
        CHECK(bench.Pointer(ui::PointerEventType::Up, moved, button));
        CHECK(hook.drags == taken && hook.ups == taken);
    }

    CHECK(view.Navigation().Revision() == revision);
    CHECK(hook.clicks == 0);
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    view.OnPointerCaptureLost(ui::PointerSource::Mouse, 0, 0);
    CHECK(hook.losses == 1);

    hook.takeOther = false;
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(view.Navigation().AnyButtonDown());
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    view.SetInteraction(nullptr);
}

// 원근 사각형(42.9절 2): Ctrl+Alt 왼쪽만 후보를 열고 카메라에 주지 않는다. 문턱 전 뗌은 왼쪽
// 클릭, 넘으면 켜져 끝점을 viewport 안으로 자르고, 켜진 동안 다른 단추를 삼키며, 뗄 때 수정키로
// 알린다. 칠하기는 점 12·틈 6 조각이다.
TEST(EditorViewport_ViewMarqueePerspective) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    RecordingInteraction hook;
    view.SetInteraction(&hook);

    // 수정키 없는 왼쪽 끌기는 카메라다.
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(10.0f, 0.0f),
                        input::MouseButton::Left));
    CHECK(!view.IsMarqueeActive());
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter + Vec2(10.0f, 0.0f),
                        input::MouseButton::Left));
    CHECK(hook.marquees == 0);

    const uint64 revisionBefore = view.Navigation().Revision();
    REQUIRE(bench.Modifier(input::Key::LeftControl, true));
    REQUIRE(bench.Modifier(input::Key::LeftAlt, true));
    // 문턱 전 뗌은 왼쪽 클릭이다.
    CHECK(
        bench.Pointer(ui::PointerEventType::Down, Vec2(100.0f, 100.0f), input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Up, Vec2(101.0f, 100.0f), input::MouseButton::Left));
    CHECK(hook.marquees == 0);
    const int32 clicks = hook.clicks;
    CHECK(clicks >= 1);
    CHECK(hook.lastClick.button == EditorViewportButton::Left);

    CHECK(
        bench.Pointer(ui::PointerEventType::Down, Vec2(100.0f, 100.0f), input::MouseButton::Left));
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(
        bench.Pointer(ui::PointerEventType::Move, Vec2(101.0f, 100.0f), input::MouseButton::Left));
    CHECK(!view.IsMarqueeActive());
    CHECK(
        bench.Pointer(ui::PointerEventType::Move, Vec2(150.0f, 130.0f), input::MouseButton::Left));
    CHECK(view.IsMarqueeActive());
    CHECK(Near(view.MarqueeStart().x, 100.0));
    CHECK(Near(view.MarqueeStart().y, 100.0));
    CHECK(Near(view.MarqueeEnd().x, 150.0));
    CHECK(Near(view.MarqueeEnd().y, 130.0));
    CHECK(view.Navigation().Revision() == revisionBefore);
    CHECK(!bench.app.IsCursorLocked(ui::PointerSource::Mouse, 0, 0));

    // 51 × 31 사각형: 가로 변마다 조각 셋(0·18·36), 세로 변마다 둘(0·18), 바탕 하나다.
    {
        ui::PaintList list(bench.allocator);
        REQUIRE(view.OnPaint(list, 0));
        CHECK(list.Boxes().Size() == 11u);
    }

    CHECK(
        bench.Pointer(ui::PointerEventType::Move, Vec2(400.0f, -50.0f), input::MouseButton::Left));
    CHECK(Near(view.MarqueeEnd().x, 319.0));
    CHECK(Near(view.MarqueeEnd().y, 0.0));

    // 켜진 동안 다른 단추는 삼킨다.
    CHECK(
        bench.Pointer(ui::PointerEventType::Down, Vec2(400.0f, -50.0f), input::MouseButton::Right));
    CHECK(!view.Navigation().AnyButtonDown());
    CHECK(bench.Pointer(ui::PointerEventType::Up, Vec2(400.0f, -50.0f), input::MouseButton::Right));
    CHECK(view.IsMarqueeActive());

    // 수정키는 뗄 때 값이다.
    REQUIRE(bench.Modifier(input::Key::LeftControl, false));
    CHECK(bench.Pointer(ui::PointerEventType::Up, Vec2(400.0f, -50.0f), input::MouseButton::Left));
    CHECK(!view.IsMarqueeActive());
    CHECK(hook.marquees == 1);
    CHECK(hook.clicks == clicks);
    CHECK(hook.lastMarquee.start == IntVec2(100, 100));
    CHECK(hook.lastMarquee.end == IntVec2(319, 0));
    CHECK(!hook.lastMarquee.modifiers.control);
    CHECK(hook.lastMarquee.modifiers.alt);
    CHECK(!hook.lastMarquee.orthographic);
    CHECK(!bench.app.HasMouseCapture(view, 0, 0));
    REQUIRE(bench.Modifier(input::Key::LeftAlt, false));
    view.SetInteraction(nullptr);
}

// 직교 사각형(42.9절 2): 수정키 없는 왼쪽이 후보다. 문턱 전 오른쪽이 끼면 왼쪽을 카메라에 넘기고
// (왼쪽+오른쪽 확대), capture를 잃으면 고르지 않고 닫는다.
TEST(EditorViewport_ViewMarqueeOrtho) {
    ViewportBench bench(EditorViewportType::Top);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    RecordingInteraction hook;
    view.SetInteraction(&hook);

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(view.Navigation().IsButtonDown(EditorViewportButton::Left));
    CHECK(view.Navigation().IsButtonDown(EditorViewportButton::Right));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(0.0f, 10.0f),
                        input::MouseButton::Right));
    CHECK(!view.IsMarqueeActive());
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.clicks == 0);
    CHECK(hook.marquees == 0);

    REQUIRE(bench.Modifier(input::Key::LeftShift, true));
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(5.0f, 5.0f),
                        input::MouseButton::Left));
    CHECK(view.IsMarqueeActive());
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter + Vec2(5.0f, 5.0f),
                        input::MouseButton::Left));
    CHECK(hook.marquees == 1);
    CHECK(hook.lastMarquee.orthographic);
    CHECK(hook.lastMarquee.modifiers.shift);
    CHECK(hook.lastMarquee.end == IntVec2(165, 125));
    REQUIRE(bench.Modifier(input::Key::LeftShift, false));

    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(bench.Pointer(ui::PointerEventType::Move, ViewTestCenter + Vec2(5.0f, 5.0f),
                        input::MouseButton::Left));
    CHECK(view.IsMarqueeActive());
    view.OnPointerCaptureLost(ui::PointerSource::Mouse, 0, 0);
    CHECK(!view.IsMarqueeActive());
    CHECK(hook.marquees == 1);
    view.SetInteraction(nullptr);
}

// 키를 기록하는 hook이다(51장 51.5절). take면 누름을 받는다.
namespace {

struct KeyInteraction final : public editor::EditorViewportInteraction {
    bool OnKey(const editor::EditorViewportKey& key) noexcept override {
        ++(key.down ? downs : ups);
        repeats += key.repeat ? 1 : 0;
        last = key;
        DropFocus(key.down);
        return take;
    }

    bool OnPress(const editor::EditorViewportPointer& pointer) noexcept override {
        pressure = pointer.pressure;
        button = pointer.button;
        DropFocus(true);
        return takeLeft;
    }

    void OnDrag(const editor::EditorViewportPointer& pointer) noexcept override {
        drags += pointer.button == button ? 1 : 0;
    }
    void OnRelease(const editor::EditorViewportPointer& pointer) noexcept override {
        releases += pointer.button == button ? 1 : 0;
    }

    Optional<input::MouseCursor>
    Cursor(const editor::EditorViewportPointer&) const noexcept override {
        return cursor;
    }
    void OnPressLost() noexcept override {
        ++losts;
    }
    bool OnWheel(const editor::EditorViewportPointer&, float notches) noexcept override {
        wheeled += notches;
        return takeWheel;
    }
    void OnOtherButtonDown(EditorViewportButton other) noexcept override {
        ++otherButtons;
        lastOther = other;
    }
    void OnHover(const Optional<editor::EditorViewportPointer>&) noexcept override {
    }

    // app이 있으면 누름을 받는 동안 초점을 비운다(입력 칸이나 창을 여는 모드).
    void DropFocus(bool down) noexcept {
        if (app != nullptr && down) {
            CHECK(app->SetFocus(0, SharedPtr<ui::Element>{}).IsOk());
        }
    }

    ui::Application* app = nullptr;
    int32 losts = 0;
    bool take = true;
    bool takeLeft = false;
    bool takeWheel = false;
    float wheeled = 0.0f;
    int32 downs = 0;
    int32 ups = 0;
    int32 repeats = 0;
    float pressure = 0.0f;
    EditorViewportButton button = EditorViewportButton::Middle;
    int32 drags = 0;
    int32 releases = 0;
    int32 otherButtons = 0;
    EditorViewportButton lastOther = EditorViewportButton::Middle;
    Optional<input::MouseCursor> cursor{};
    editor::EditorViewportKey last{};
};

} // namespace

// hook이 받은 누름의 사용자가 지금 누르고 있는 수정키다.
TEST(EditorViewportView_HeldModifiersFollowKeys) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    KeyInteraction hook;
    hook.takeLeft = true;
    view.SetInteraction(&hook);
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(!view.HeldModifiers().shift);
    (void)bench.Key(input::Key::LeftShift, true);
    CHECK(view.HeldModifiers().shift && !view.HeldModifiers().control);
    (void)bench.Key(input::Key::LeftShift, false);
    CHECK(!view.HeldModifiers().shift);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));
    view.SetInteraction(nullptr);
}

// 휠은 hook이 카메라보다 먼저 받는다. 카메라를 끄는 동안에는 카메라 몫이다.
TEST(EditorViewportView_WheelHookFirst) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    KeyInteraction hook;
    view.SetInteraction(&hook);
    const uint64 start = view.Navigation().Revision();
    hook.takeWheel = true;
    CHECK(bench.Wheel(ViewTestCenter, 1.0f));
    CHECK(hook.wheeled == 1.0f && view.Navigation().Revision() == start);
    hook.takeWheel = false;
    CHECK(bench.Wheel(ViewTestCenter, 1.0f));
    CHECK(hook.wheeled == 2.0f && view.Navigation().Revision() != start);

    // hook이 받은 누름 중의 휠은 받지 않아도 카메라에 가지 않는다.
    hook.takeLeft = true;
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    const uint64 pressed = view.Navigation().Revision();
    CHECK(bench.Wheel(ViewTestCenter, 1.0f));
    CHECK(hook.wheeled == 3.0f && view.Navigation().Revision() == pressed);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));

    // hook이 받지 않은 누름 중의 휠은 카메라의 것이다.
    hook.takeLeft = false;
    hook.takeWheel = true;
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(bench.Wheel(ViewTestCenter, 1.0f));
    CHECK(hook.wheeled == 3.0f);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    view.SetInteraction(nullptr);
}

TEST(EditorViewportView_KeyHookFirst) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    KeyInteraction hook;
    view.SetInteraction(&hook);
    REQUIRE(bench.app.SetFocus(0, view));

    // 받은 키는 비행 조작이 모른다. 뗌도 hook에 온다.
    CHECK(bench.Key(input::Key::W, true));
    CHECK(hook.downs == 1);
    CHECK(hook.last.key == input::Key::W);
    CHECK(!view.Navigation().IsKeyDown(input::Key::W));
    CHECK(bench.Key(input::Key::W, false));
    CHECK(hook.ups == 1);
    CHECK(!hook.last.down);

    // 받지 않은 키는 비행 조작이 기억하고, 그 뗌은 hook에 오지 않는다.
    hook.take = false;
    (void)bench.Key(input::Key::W, true);
    CHECK(hook.downs == 2);
    CHECK(view.Navigation().IsKeyDown(input::Key::W));
    (void)bench.Key(input::Key::W, false);
    CHECK(hook.ups == 1);
    CHECK(!view.Navigation().IsKeyDown(input::Key::W));

    // 카메라를 끄는 중에 누른 키는 hook에 오지 않는다.
    hook.take = true;
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    (void)bench.Key(input::Key::W, true);
    CHECK(hook.downs == 2);
    CHECK(view.Navigation().IsKeyDown(input::Key::W));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    // 단추를 놓은 뒤의 되풀이와 뗌도 조작 몫이다. 조작에 눌린 키가 남지 않는다.
    CHECK(!bench.Repeat(input::Key::W) || hook.repeats == 0);
    CHECK(hook.downs == 2);
    (void)bench.Key(input::Key::W, false);
    CHECK(!view.Navigation().IsKeyDown(input::Key::W));

    // hook이 받은 누름(붓 끌기) 중에는 키가 온다. 마우스 압력은 1이다.
    hook.takeLeft = true;
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.pressure == 1.0f);
    CHECK(bench.Key(input::Key::LeftBracket, true));
    CHECK(hook.downs == 3);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left));

    // 쥔 키는 초점을 잃거나 hook을 떼면 뗌으로 끝난다.
    const int32 upsBefore = hook.ups;
    view.OnFocusLost(0);
    CHECK(hook.ups == upsBefore + 1);
    CHECK(hook.last.key == input::Key::LeftBracket);
    CHECK(!hook.last.down);
    CHECK(bench.Key(input::Key::A, true));
    view.SetInteraction(nullptr);
    CHECK(hook.ups == upsBefore + 2);
    CHECK(hook.last.key == input::Key::A);
}

// 받는 동안 초점을 옮긴 키와 누름은 그 자리에서 끝난다. 쥔 것으로 남지 않아 다음 비행 키와 카메라
// 끌기가 그대로 된다.
TEST(EditorViewportView_HookMovesFocus) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    KeyInteraction hook;
    view.SetInteraction(&hook);
    REQUIRE(bench.app.SetFocus(0, view));
    hook.app = &bench.app;
    CHECK(bench.Key(input::Key::W, true));
    CHECK(hook.downs == 1 && hook.ups == 1);
    CHECK(!hook.last.down);

    hook.takeLeft = true;
    CHECK(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left));
    CHECK(hook.losts == 1);
    (void)bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left);
    CHECK(hook.releases == 0);

    // 다시 초점을 받은 뒤 오른쪽을 끌며 누른 W는 비행 키다.
    hook.app = nullptr;
    hook.takeLeft = false;
    REQUIRE(bench.app.SetFocus(0, view));
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    (void)bench.Key(input::Key::W, true);
    CHECK(hook.downs == 1);
    CHECK(view.Navigation().IsKeyDown(input::Key::W));
    (void)bench.Key(input::Key::W, false);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.losts == 1 && hook.ups == 1);
    view.SetInteraction(nullptr);
}

TEST(EditorViewportView_HookTakesAnyButton) {
    ViewportBench bench(EditorViewportType::Perspective);
    REQUIRE(bench.ok);
    EditorViewportView& view = *bench.view;
    KeyInteraction hook;
    hook.takeLeft = true;
    view.SetInteraction(&hook);

    // 받은 오른쪽 누름은 카메라를 돌리지 않는다. 다른 단추의 누름은 알리기만 하고, 그 뗌은 받은
    // 누름을 끝내지 않는다.
    const uint64 revision = view.Navigation().Revision();
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.button == EditorViewportButton::Right);
    CHECK(bench.MoveBy(ViewTestCenter + Vec2{30, 0}, Vec2{30, 0}));
    CHECK(hook.drags == 1);
    (void)bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Left);
    CHECK(hook.otherButtons == 1 && hook.lastOther == EditorViewportButton::Left);
    CHECK(hook.button == EditorViewportButton::Right);
    (void)bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Left);
    CHECK(hook.releases == 0);
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Right));
    CHECK(hook.releases == 1);
    CHECK(view.Navigation().Revision() == revision);

    // 받지 않으면 카메라 몫이다.
    hook.takeLeft = false;
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, ViewTestCenter, input::MouseButton::Middle));
    CHECK(hook.button == EditorViewportButton::Middle);
    CHECK(view.Navigation().IsButtonDown(EditorViewportButton::Middle));
    CHECK(bench.Pointer(ui::PointerEventType::Up, ViewTestCenter, input::MouseButton::Middle));

    // 커서도 hook이 먼저다.
    const input::MouseCursor plain = view.QueryMouseCursor(ViewTestCenter);
    CHECK(plain == input::MouseCursor::Arrow);
    hook.cursor = input::MouseCursor::Crosshair;
    CHECK(view.QueryMouseCursor(ViewTestCenter) == input::MouseCursor::Crosshair);
    view.SetInteraction(nullptr);
    CHECK(view.QueryMouseCursor(ViewTestCenter) == plain);
}

} // namespace editor_viewport_view_tests_file
