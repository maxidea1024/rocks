#include "GraphWireEditTestBench.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 끌어서 확대하는 시험이다(Docs/Design/NodeGraph 11.4.15절 GD-V130): 버튼 짝 셋, 누른 자리 고정,
// 나머지 모으기, 1:1 넘기, marquee와 노드 끌기에서 넘겨받기, 듣지 않는 몸짓.

using namespace rocks;

namespace graph_canvas_pan_tests_file {

using namespace rocks::editor::test::wire_edit;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using input::MouseButton;

namespace {

constexpr float Tolerance = 1e-2f;
// 확대 두 단계의 거리다(1 px이 0.04단계).
constexpr float TwoSteps = 50;
constexpr Vec2 PressPoint{300, 340};

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

int32 LevelsFromDefault(const GraphCanvas& canvas) noexcept {
    return static_cast<int32>(canvas.View().zoomLevel) - static_cast<int32>(GraphDefaultZoomLevel);
}

} // namespace

// 오른쪽 버튼에 왼쪽이나 가운데 버튼, Alt를 더하면 확대다. 왼쪽으로 끌면 줄고 오른쪽·아래로 끌면
// 늘어난다. 누른 점은 그대로 있고 메뉴는 뜨지 않는다.
TEST(GraphView_DragZoomButtons) {
    const struct {
        MouseButton with;
        bool alt;
    } pairs[] = {
        {MouseButton::Left, false}, {MouseButton::Middle, false}, {MouseButton::Left, true}};
    for (const auto& pair : pairs) {
        WireEditBench zoom;
        REQUIRE(zoom.ok);
        GraphCanvas& canvas = zoom.Canvas();
        const Vec2 pressed = canvas.View().PanelToGraph(PressPoint);
        REQUIRE(zoom.Press(PressPoint, MouseButton::Right));
        REQUIRE(pair.alt ? zoom.Key(input::Key::LeftAlt, true) : zoom.Press(PressPoint, pair.with));
        CHECK(canvas.Panning());
        REQUIRE(zoom.MoveTo(PressPoint - Vec2{TwoSteps, 0}));
        CHECK(LevelsFromDefault(canvas) == -2);
        CHECK(Near(canvas.View().GraphToPanel(pressed), PressPoint));
        REQUIRE(zoom.MoveTo(PressPoint - Vec2{TwoSteps, -TwoSteps * 0.5f}));
        CHECK(LevelsFromDefault(canvas) == -1);
        CHECK(!canvas.MarqueeBox() && !canvas.SliceLine());
        REQUIRE(pair.alt ? zoom.Key(input::Key::LeftAlt, false)
                         : zoom.Release(PressPoint, pair.with));
        REQUIRE(zoom.Release(PressPoint, MouseButton::Right));
        CHECK(!canvas.Panning());
        CHECK(zoom.bench.menus == 0);
    }
}

// 단계가 되지 않은 이동은 다음 이동에 더한다.
TEST(GraphView_DragZoomRemainder) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    REQUIRE(zoom.Press(PressPoint, MouseButton::Right));
    REQUIRE(zoom.Press(PressPoint, MouseButton::Left));
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{10, 0}));
    CHECK(LevelsFromDefault(canvas) == 0);
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{20, 0}));
    CHECK(LevelsFromDefault(canvas) == -1);
    // 남은 0.2단계만큼 덜 간다.
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{35, 0}));
    CHECK(LevelsFromDefault(canvas) == -1);
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{45, 0}));
    CHECK(LevelsFromDefault(canvas) == -2);
}

// 1:1 위로는 Ctrl을 누르고 있을 때만 간다.
TEST(GraphView_DragZoomPastDefault) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    REQUIRE(zoom.Press(PressPoint, MouseButton::Right));
    REQUIRE(zoom.Press(PressPoint, MouseButton::Left));
    REQUIRE(zoom.MoveTo(PressPoint + Vec2{TwoSteps, 0}));
    CHECK(LevelsFromDefault(canvas) == 0);
    REQUIRE(zoom.Key(input::Key::LeftControl, true));
    REQUIRE(zoom.MoveTo(PressPoint + Vec2{TwoSteps * 2, 0}));
    CHECK(LevelsFromDefault(canvas) == 2);
}

// 다른 버튼을 떼면 다시 보기를 옮긴다.
TEST(GraphView_DragZoomBackToPan) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    REQUIRE(zoom.Press(PressPoint, MouseButton::Right));
    REQUIRE(zoom.Press(PressPoint, MouseButton::Middle));
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{TwoSteps, 0}));
    CHECK(LevelsFromDefault(canvas) == -2);
    REQUIRE(zoom.Release(PressPoint - Vec2{TwoSteps, 0}, MouseButton::Middle));
    CHECK(canvas.Panning());
    const Vec2 held = canvas.View().PanelToGraph({200, 200});
    REQUIRE(zoom.MoveTo(PressPoint - Vec2{TwoSteps, 30}));
    CHECK(LevelsFromDefault(canvas) == -2);
    CHECK(Near(canvas.View().GraphToPanel(held), {200, 170}));
}

// marquee 중에 오른쪽 버튼을 누르면 지금까지의 선택을 확정하고 확대로 넘어간다.
TEST(GraphView_DragZoomFromMarquee) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    const Vec2 to{300, 200};
    REQUIRE(zoom.Press({20, 20}));
    REQUIRE(zoom.MoveTo(to));
    REQUIRE(canvas.MarqueeBox());
    REQUIRE(zoom.Press(to, MouseButton::Right));
    CHECK(!canvas.MarqueeBox() && canvas.Panning());
    CHECK(zoom.OnlySelected() == SampleParamA);
    REQUIRE(zoom.MoveTo(to - Vec2{TwoSteps, 0}));
    CHECK(LevelsFromDefault(canvas) == -2);
    // 왼쪽 버튼을 먼저 떼도 오른쪽 버튼으로 계속 보기를 옮긴다.
    REQUIRE(zoom.Release(to - Vec2{TwoSteps, 0}, MouseButton::Left));
    CHECK(canvas.Panning());
    const Vec2 held = canvas.View().PanelToGraph({200, 200});
    REQUIRE(zoom.MoveTo(to - Vec2{TwoSteps, 30}));
    CHECK(LevelsFromDefault(canvas) == -2);
    CHECK(Near(canvas.View().GraphToPanel(held), {200, 170}));
    REQUIRE(zoom.Release(to - Vec2{TwoSteps, 30}, MouseButton::Right));
    CHECK(!canvas.Panning() && zoom.bench.menus == 0);
    CHECK(zoom.OnlySelected() == SampleParamA);
}

// 취소한 몸짓의 왼쪽 버튼을 아직 누르고 있어도 오른쪽 버튼으로 확대한다.
TEST(GraphView_DragZoomAfterCancel) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    const Vec2 to{300, 200};
    REQUIRE(zoom.Press({20, 20}));
    REQUIRE(zoom.MoveTo(to));
    REQUIRE(canvas.CancelInteraction());
    REQUIRE(zoom.Press(to, MouseButton::Right));
    CHECK(canvas.Panning());
    REQUIRE(zoom.MoveTo(to - Vec2{TwoSteps, 0}));
    CHECK(LevelsFromDefault(canvas) == -2);
    REQUIRE(zoom.Release(to - Vec2{TwoSteps, 0}, MouseButton::Right));
    REQUIRE(zoom.Release(to - Vec2{TwoSteps, 0}, MouseButton::Left));
    CHECK(!canvas.Panning() && zoom.bench.menus == 0);
    CHECK(canvas.Selection().IsEmpty());
}

// 노드를 끄는 중이면 옮기기를 확정하고(undo 하나) 넘어간다.
TEST(GraphView_DragZoomFromNodeDrag) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    const Vec2 grab = zoom.Grab(SampleParamA);
    REQUIRE(zoom.Press(grab));
    REQUIRE(zoom.MoveTo(grab + Vec2{64, 0}));
    REQUIRE(zoom.Press(grab + Vec2{64, 0}, MouseButton::Right));
    CHECK(canvas.Panning());
    CHECK(zoom.model->InteractionOwner() == nullptr && zoom.model->CanUndo());
    const Optional<Box2<float>> moved = canvas.NodeBounds(SampleParamA);
    REQUIRE(moved);
    CHECK(Near(moved->min, WirePlaceParamA + Vec2{64, 0}));
    REQUIRE(zoom.MoveTo(grab + Vec2{64 - TwoSteps, 0}));
    CHECK(LevelsFromDefault(canvas) == -2);
    REQUIRE(zoom.Release(grab, MouseButton::Right));
    REQUIRE(zoom.Release(grab, MouseButton::Left));
    CHECK(zoom.UndoesToStart());
}

// 연결을 끌거나 자르는 중에는 오른쪽 버튼을 듣지 않는다.
TEST(GraphView_DragZoomKeepsConnect) {
    WireEditBench zoom;
    REQUIRE(zoom.ok);
    GraphCanvas& canvas = zoom.Canvas();
    const Vec2 pin = zoom.Pin({SampleParamA, zoom.bench.env.pinValue, PinDirection::Output});
    REQUIRE(zoom.Press(pin));
    REQUIRE(zoom.MoveTo(WireEmptyPoint));
    REQUIRE(zoom.Press(WireEmptyPoint, MouseButton::Right));
    CHECK(!canvas.Panning() && canvas.ConnectDragOpen());
    REQUIRE(zoom.Release(WireEmptyPoint, MouseButton::Right));
    CHECK(zoom.bench.menus == 0);
    CHECK(canvas.ConnectDragOpen());
    CHECK(zoom.Escape());
    REQUIRE(zoom.Release(WireEmptyPoint));

    REQUIRE(zoom.Key(input::Key::LeftAlt, true));
    REQUIRE(zoom.Press(zoom.AboveData()));
    REQUIRE(zoom.MoveTo(zoom.BelowData()));
    REQUIRE(zoom.Press(zoom.BelowData(), MouseButton::Right));
    CHECK(!canvas.Panning() && canvas.SliceLine());
    REQUIRE(zoom.Release(zoom.BelowData(), MouseButton::Right));
    REQUIRE(zoom.Release(zoom.BelowData()));
    REQUIRE(zoom.Key(input::Key::LeftAlt, false));
    CHECK(zoom.EdgeCount() == 1);
}

} // namespace graph_canvas_pan_tests_file
