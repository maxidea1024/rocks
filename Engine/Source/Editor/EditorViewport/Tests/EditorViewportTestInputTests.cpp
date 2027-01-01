// 셸 self-test가 viewport를 누르는 공용 함수의 시험이다(Docs/Design/RocksStrata 51.9절): 배율과
// 자리가 있는 창에서 물리 픽셀이 그대로 도착하고, 찾은 자리가 이동 gizmo의 축을 잡는다.
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportTestInput.h>
#include <EditorViewport/EditorViewportView.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::test::editor_viewport_test_input_tests_file {

namespace {

using editor::EditorViewportGizmoFrame;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportPointer;
using editor::EditorViewportView;

constexpr Vec2 InputViewSize{640.0f, 480.0f};
constexpr float InputViewScale = 1.5f;
constexpr double InputPixelTolerance = 0.01;
constexpr double GrabDistance = 40.0;

// 누름을 받아 자리를 적는다.
struct PressRecorder final : editor::EditorViewportInteraction {
    bool OnPress(const EditorViewportPointer& pointer) noexcept override {
        pressed = pointer.pixel;
        ++presses;
        return pointer.button == editor::EditorViewportButton::Left;
    }

    void OnDrag(const EditorViewportPointer& pointer) noexcept override {
        dragged = pointer.pixel;
    }

    void OnRelease(const EditorViewportPointer&) noexcept override {
        ++releases;
    }

    void OnPressLost() noexcept override {
    }

    void OnHover(const Optional<EditorViewportPointer>&) noexcept override {
    }

    void OnClick(const editor::EditorViewportClick&) noexcept override {
    }

    void OnMarquee(const editor::EditorViewportMarquee&) noexcept override {
    }

    Vec2d pressed{};
    Vec2d dragged{};
    int32 presses = 0;
    int32 releases = 0;
};

// 창의 (30, 20)에서 시작하고 배율이 1.5인 viewport다.
struct InputBench {
    InputBench() noexcept : app(allocator) {
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<EditorViewportView>::TryMake(allocator, allocator, nullptr,
                                                           editor::EditorViewportType::Perspective);
        REQUIRE(root && made && root.Value()->TryAddChild(made.Value()));
        view = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root.Value());
        app.BeginFrame();
        const ui::AffineTransform2D placed{InputViewScale, 0, 0, InputViewScale, 30.0f, 20.0f};
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(InputViewSize, placed), InputViewScale));
    }

    ~InputBench() {
        view->SetInteraction(nullptr);
        app.SetRoot({});
    }

    InputBench(const InputBench&) = delete;
    InputBench& operator=(const InputBench&) = delete;

    SystemAllocator allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<EditorViewportView> view;
};

bool IsPixel(const Vec2d& actual, const Vec2d& expected) noexcept {
    return math::Abs(actual.x - expected.x) <= InputPixelTolerance &&
           math::Abs(actual.y - expected.y) <= InputPixelTolerance;
}

} // namespace

// 배율과 자리가 있어도 view의 물리 픽셀이 그대로 도착한다. 창에 없는 view에는 보내지 않는다.
TEST(EditorViewport_TestPointerReachesThePixel) {
    InputBench bench;
    PressRecorder hook;
    bench.view->SetInteraction(&hook);
    REQUIRE(bench.view->PixelSize() == IntVec2(960, 720));

    const Vec2d from(100.0, 60.0);
    const Vec2d to(900.0, 700.0);
    CHECK(editor::SendEditorViewportPointer(*bench.view, ui::PointerEventType::Down, from));
    CHECK(editor::SendEditorViewportPointer(*bench.view, ui::PointerEventType::Move, to));
    CHECK(editor::SendEditorViewportPointer(*bench.view, ui::PointerEventType::Up, to));
    CHECK(hook.presses == 1 && hook.releases == 1);
    CHECK(IsPixel(hook.pressed, from) && IsPixel(hook.dragged, to));

    auto loose = SharedPtr<EditorViewportView>::TryMake(bench.allocator, bench.allocator, nullptr,
                                                        editor::EditorViewportType::Top);
    REQUIRE(loose);
    CHECK(!editor::SendEditorViewportPointer(*loose.Value(), ui::PointerEventType::Down, from));
}

// 찾은 자리에서 누르면 이동 축 하나가 잡히고, 끄는 길이는 청한 만큼이다. 화면 밖의 gizmo는 없다.
TEST(EditorViewport_MoveGrabHitsAnAxis) {
    InputBench bench;
    const editor::EditorViewportCamera& camera = bench.view->Navigation().Camera();
    const auto projection = editor::EditorViewportProjection::Make(camera, bench.view->PixelSize());
    REQUIRE(projection);
    const Vec3d eye = camera.perspective.location;
    const Vec3d forward = editor::EditorViewportAxesOf(camera.perspective.rotation).forward;

    EditorViewportGizmoFrame frame;
    frame.origin = eye + forward * 1000.0;
    const auto grab = editor::FindGizmoMoveGrab(*bench.view, frame, GrabDistance);
    REQUIRE(grab);
    CHECK(math::Abs((grab->to - grab->from).Length() - GrabDistance) <= InputPixelTolerance);
    editor::EditorViewportGizmoState state;
    state.frame = frame;
    state.dpiScale = bench.view->DpiScale();
    const EditorViewportGizmoPart part =
        editor::HitTestEditorViewportGizmo(*projection, state, grab->from);
    CHECK(part == EditorViewportGizmoPart::TranslateX ||
          part == EditorViewportGizmoPart::TranslateY ||
          part == EditorViewportGizmoPart::TranslateZ);

    frame.origin = eye - forward * 1000.0;
    CHECK(!editor::FindGizmoMoveGrab(*bench.view, frame, GrabDistance));
}

} // namespace rocks::test::editor_viewport_test_input_tests_file
