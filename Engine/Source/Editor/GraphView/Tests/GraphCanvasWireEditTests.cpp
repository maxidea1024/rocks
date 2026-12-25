#include "GraphWireEditTestBench.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphSliceLine.h>
#include <TestSupport/Test.h>

// 연결선 편집 시험이다(Docs/Design/NodeGraph 11.4.15절 GD-V127·GD-V128·GD-V131·GD-V132): 두 번 눌러
// 재경유 넣기, 자르기 선, 연결선에서 연 노드 메뉴, 연결선 툴팁.

using namespace rocks;

namespace graph_canvas_wire_edit_tests_file {

using namespace rocks::editor::test::wire_edit;
using editor::GraphActionMenu;
using editor::GraphCanvas;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::GraphPinRef;
using editor::GraphWireShape;

namespace {

constexpr float Tolerance = 1e-2f;
constexpr double WireTipDelay = 0.5;

bool Near(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance;
}

// 열린 노드 메뉴에서 이름이 name인 항목을 고른다.
bool ChooseEntry(WireEditBench& wire, StringView name) noexcept {
    GraphActionMenu* menu = wire.Canvas().OpenedActionMenu();
    if (menu == nullptr) {
        return false;
    }

    for (usize index = 0; index < menu->EntryCount(); ++index) {
        if (menu->EntryAt(index).displayName == name) {
            return menu->ChooseEntry(index) && wire.bench.Paint();
        }
    }

    return false;
}

} // namespace

// 두 번 누르면 재경유의 가운데가 누른 자리에 온다. 새 노드만 고르고 undo 하나다.
TEST(GraphView_WireEditInsertReroute) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const TestEnv& env = wire.bench.env;
    const usize nodes = wire.NodeCount();
    const Vec2 at = wire.WirePoint(wire.AToAdd(), 0.4f);
    REQUIRE(canvas.HitTestGraph(at).kind == GraphHitKind::Wire);
    REQUIRE(wire.DoubleClick(at));
    CHECK(wire.NodeCount() == nodes + 1);
    CHECK(wire.model->lastTitle.View() == "Create Reroute Node");
    const Guid added = wire.OnlySelected();
    REQUIRE(!(added == Guid{}));
    CHECK(!wire.HasEdge(wire.AToAdd()));
    CHECK(wire.HasEdge(MakeEdge(SampleParamA, env.pinValue, added, env.pinIn)));
    CHECK(wire.HasEdge(MakeEdge(added, env.pinOut, SampleAdd, env.pinA)));
    const Optional<Box2<float>> bounds = canvas.NodeBounds(added);
    REQUIRE(bounds);
    CHECK(Near(canvas.View().GraphToPanel(bounds->Center()), at));
    CHECK(wire.UndoesToStart());
    CHECK(wire.NodeCount() == nodes);
}

// 수식키를 누르고 있거나 읽기 전용이면 넣지 않는다. Flow 연결에는 재경유(Data 핀)가 들어가지
// 않는다. 한 번 누르기는 아무것도 넣지 않는다.
TEST(GraphView_WireEditInsertRerouteRefused) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const usize nodes = wire.NodeCount();
    const Vec2 at = wire.WirePoint(wire.AToAdd(), 0.5f);
    REQUIRE(wire.Click(at));
    CHECK(wire.NodeCount() == nodes);
    for (const input::Key key :
         {input::Key::LeftControl, input::Key::LeftAlt, input::Key::LeftShift}) {
        REQUIRE(wire.Key(key, true));
        REQUIRE(wire.Press(at, input::MouseButton::Left, 2));
        CHECK(wire.NodeCount() == nodes);
        CHECK(canvas.CancelInteraction());
        REQUIRE(wire.Release(at));
        REQUIRE(wire.Key(key, false));
        CHECK(wire.EdgeCount() == 4);
    }

    REQUIRE(wire.DoubleClick(wire.WirePoint(wire.Flow(), 0.5f)));
    CHECK(wire.NodeCount() == nodes);
    CHECK(!wire.model->CanUndo());

    wire.model->readOnly = true;
    REQUIRE(wire.DoubleClick(at));
    CHECK(wire.NodeCount() == nodes);
}

// 주석 상자 안을 지나는 연결선도 두 번 눌러 나누고 자를 수 있다. 주석 몸통은 빈 곳이다.
TEST(GraphView_WireEditInsideComment) {
    const Box2<float> comment({230, 8}, {430, 560});
    WireEditBench wire(comment);
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const usize nodes = wire.NodeCount();
    const Vec2 at = wire.WirePoint(wire.BToDefaults(), 0.5f);
    REQUIRE(canvas.HitTestGraph(at).kind == GraphHitKind::Wire);
    REQUIRE(wire.DoubleClick(at));
    CHECK(wire.NodeCount() == nodes + 1);
    REQUIRE(wire.UndoesToStart());

    const Vec2 below = wire.BelowData();
    REQUIRE(comment.ContainsStrictly(canvas.View().PanelToGraph(below)));
    REQUIRE(canvas.HitTestGraph(below).kind == GraphHitKind::None);
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press(below));
    REQUIRE(wire.MoveTo({below.x, wire.WirePoint(wire.Flow(), 0.5f).y + 20}));
    CHECK(canvas.SlicedWireCount() == 1);
    REQUIRE(wire.Release({below.x, wire.WirePoint(wire.Flow(), 0.5f).y + 20}));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(!wire.HasEdge(wire.Flow()));
    CHECK(wire.UndoesToStart());
}

// 선에 걸린 연결을 모두 끊는다. 선택은 그대로이고 undo 하나다.
TEST(GraphView_WireEditSlice) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const Guid chosen[] = {SampleParamA};
    canvas.SetSelection(chosen);
    const Vec2 from = wire.AboveData();
    const Vec2 to = wire.BelowData();
    REQUIRE(canvas.HitTestGraph(from).kind == GraphHitKind::None);
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press(from));
    CHECK(!canvas.SliceLine());
    REQUIRE(wire.MoveTo(to));
    const Optional<editor::GraphSliceLine> line = canvas.SliceLine();
    REQUIRE(line);
    CHECK(Near(line->start, from) && Near(line->end, to));
    CHECK(canvas.SlicedWireCount() == 3);
    CHECK(wire.EdgeCount() == 4);
    REQUIRE(wire.Release(to));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(!canvas.SliceLine() && canvas.SlicedWireCount() == 0);
    CHECK(wire.EdgeCount() == 1 && wire.HasEdge(wire.Flow()));
    CHECK(wire.model->lastTitle.View() == "Slice Connections");
    CHECK(wire.OnlySelected() == SampleParamA);
    CHECK(wire.UndoesToStart());

    // 하나만 걸리면 하나 끊기의 제목이다.
    const Vec2 between{
        from.x,
        (wire.WirePoint(wire.AToAdd(), 0.5f).y + wire.WirePoint(wire.BToAdd(), 0.5f).y) * 0.5f};
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Drag(from, between));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(wire.EdgeCount() == 3 && !wire.HasEdge(wire.AToAdd()));
    CHECK(wire.model->lastTitle.View() == "Break Pin Link");
    CHECK(wire.UndoesToStart());
}

// 꺾은선 모양에서도 그려진 선에 걸린다.
TEST(GraphView_WireEditSliceLineShape) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    wire.Canvas().SetWireShape(GraphWireShape::Line);
    REQUIRE(wire.bench.Paint());
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Drag(wire.AboveData(), wire.BelowData()));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(wire.EdgeCount() == 1 && wire.HasEdge(wire.Flow()));
}

// 움직이지 않은 Alt 클릭은 누른 연결 하나를 끊는다. 빈 곳이면 여느 빈 곳 클릭이다. 문턱 안의
// 흔들림도 클릭이다.
TEST(GraphView_WireEditSliceClick) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const Vec2 at = wire.WirePoint(wire.BToDefaults(), 0.5f);
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press(at));
    CHECK(wire.EdgeCount() == 4);
    REQUIRE(wire.MoveTo(at + Vec2{2, 0}));
    CHECK(!canvas.SliceLine());
    REQUIRE(wire.Release(at + Vec2{2, 0}));
    CHECK(wire.EdgeCount() == 3 && !wire.HasEdge(wire.BToDefaults()));
    REQUIRE(wire.UndoesToStart());

    const Guid chosen[] = {SampleParamA};
    canvas.SetSelection(chosen);
    REQUIRE(wire.Click(WireEmptyPoint));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(canvas.Selection().IsEmpty());
    CHECK(!wire.model->CanUndo());
}

// Alt를 떼면 선이 사라지고, 다시 누르면 나온다. 놓을 때 Alt가 없으면 끊지 않는다.
TEST(GraphView_WireEditSliceNeedsAlt) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const Vec2 to = wire.BelowData();
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press(wire.AboveData()));
    REQUIRE(wire.MoveTo(to));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(!canvas.SliceLine() && canvas.SlicedWireCount() == 0);
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    CHECK(canvas.SliceLine() && canvas.SlicedWireCount() == 3);
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    REQUIRE(wire.Release(to));
    CHECK(wire.EdgeCount() == 4 && !wire.model->CanUndo());
}

// Escape와 capture 잃음은 취소다.
TEST(GraphView_WireEditSliceCancel) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const Vec2 to = wire.BelowData();
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press(wire.AboveData()));
    REQUIRE(wire.MoveTo(to));
    CHECK(wire.Escape());
    CHECK(!canvas.SliceLine() && canvas.SlicedWireCount() == 0);
    REQUIRE(wire.Release(to));
    CHECK(wire.EdgeCount() == 4);

    REQUIRE(wire.Press(wire.AboveData()));
    REQUIRE(wire.MoveTo(to));
    CHECK(canvas.SliceLine());
    wire.bench.app.ReleasePointerCaptures(canvas);
    REQUIRE(wire.bench.Paint());
    CHECK(!canvas.SliceLine() && canvas.SlicedWireCount() == 0);
    REQUIRE(wire.Release(to));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(wire.EdgeCount() == 4 && !wire.model->CanUndo());
}

// 읽기 전용 그래프의 Alt 끌기는 고른 것에서 빼는 marquee다.
TEST(GraphView_WireEditSliceReadOnly) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const Guid chosen[] = {SampleParamA, SampleAdd};
    canvas.SetSelection(chosen);
    wire.model->readOnly = true;
    REQUIRE(wire.Key(input::Key::LeftAlt, true));
    REQUIRE(wire.Press({20, 20}));
    REQUIRE(wire.MoveTo({300, 200}));
    CHECK(!canvas.SliceLine() && canvas.MarqueeBox());
    REQUIRE(wire.Release({300, 200}));
    REQUIRE(wire.Key(input::Key::LeftAlt, false));
    CHECK(wire.OnlySelected() == SampleAdd);
    CHECK(wire.EdgeCount() == 4);
}

// 연결선에서 연 메뉴는 고른 노드를 두 끝 사이에 끼운다.
TEST(GraphView_WireEditMenuInserts) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    const TestEnv& env = wire.bench.env;
    canvas.SetOnContextMenu({});
    const Vec2 at = wire.WirePoint(wire.AToAdd(), 0.5f);
    REQUIRE(wire.Press(at, input::MouseButton::Right));
    REQUIRE(wire.Release(at, input::MouseButton::Right));
    REQUIRE(canvas.ActionMenuOpen());
    REQUIRE(ChooseEntry(wire, "Add"));
    const Guid added = wire.OnlySelected();
    REQUIRE(!(added == Guid{}));
    CHECK(!wire.HasEdge(wire.AToAdd()));
    CHECK(wire.HasEdge(MakeEdge(SampleParamA, env.pinValue, added, env.pinA)));
    CHECK(wire.HasEdge(MakeEdge(added, env.pinResult, SampleAdd, env.pinA)));
    CHECK(wire.UndoesToStart());
}

// 호스트가 문맥 메뉴를 맡으면 연결선도 호스트가 받는다.
TEST(GraphView_WireEditMenuHost) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    const Vec2 at = wire.WirePoint(wire.AToAdd(), 0.5f);
    REQUIRE(wire.Press(at, input::MouseButton::Right));
    REQUIRE(wire.Release(at, input::MouseButton::Right));
    CHECK(wire.bench.menus == 1);
    CHECK(wire.bench.menuKind == editor::GraphContextMenuKind::Wire);
    CHECK(!wire.Canvas().ActionMenuOpen());
}

// 연결선 위에 머물면 두 끝을 알리는 툴팁이 뜬다. 나가는 핀은 이름이 없어도 된다. 마지막 줄은
// 들어가는 핀의 이름이다. 벗어나면 닫힌다.
TEST(GraphView_WireEditToolTip) {
    WireEditBench wire;
    REQUIRE(wire.ok);
    GraphCanvas& canvas = wire.Canvas();
    REQUIRE(wire.bench.app.SetToolTipTiming(WireTipDelay, 0.0));
    const auto wait = [&]() noexcept {
        wire.bench.clock.Advance(WireTipDelay * 2.0);
        wire.bench.app.BeginFrame();
        const bool painted = wire.bench.Paint();
        wire.bench.app.BeginFrame();
        return painted && wire.bench.Paint();
    };
    REQUIRE(wire.MoveTo(WireEmptyPoint));
    CHECK(!canvas.HasToolTip());
    REQUIRE(wire.MoveTo(wire.WirePoint(wire.BToAdd(), 0.5f)));
    REQUIRE(canvas.HoveredWire());
    CHECK(canvas.HasToolTip());
    REQUIRE(wait());
    CHECK(wire.bench.app.IsToolTipOpen(0));
    CHECK(wire.bench.shaper->LastText() == "B");

    REQUIRE(wire.MoveTo(WireEmptyPoint));
    REQUIRE(wait());
    CHECK(!canvas.HasToolTip() && !wire.bench.app.IsToolTipOpen(0));
}

} // namespace graph_canvas_wire_edit_tests_file
