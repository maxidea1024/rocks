#include "GraphLinkedNodeTestBench.h"
#include "GraphViewTestIconProbe.h"
#include "../Private/GraphNodeMarkLayer.h"

#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphNodeMarkSource.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

#include <Base/InitializerList.h>

// 노드에 다는 누를 수 있는 표시의 시험이다(Docs/Design/NodeGraph 11.4.25절 GD-V184).

using namespace rocks;

namespace graph_node_mark_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphCanvas;
using editor::GraphContextMenuKind;
using editor::GraphNodeElement;
using editor::GraphNodeMark;
using editor::GraphNodeMarkLayer;
using editor::GraphNodeMarkSize;
using editor::GraphNodeMarkSource;
using editor::GraphViewTransform;
using editor::test::CanvasViewport;
using editor::test::GraphViewTestIconProbe;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr float HalfMark = GraphNodeMarkSize * 0.5f;
constexpr double ToolTipDelay = 0.5;
constexpr ui::VectorImageKey Eye = ui::VectorImageKey::FromPath("Common/Visible");
constexpr LinearColor EyeColor{1.0f, 0.5f, 0.25f, 1.0f};

bool Near(Vec2 actual, Vec2 expected) noexcept {
    return math::Abs(actual.x - expected.x) <= Tolerance &&
           math::Abs(actual.y - expected.y) <= Tolerance;
}

// 시험이 고른 노드에 눈을 단다. 물은 횟수와 누른 노드를 적는다.
class MarkProbe final : public GraphNodeMarkSource {
public:
    explicit MarkProbe(Allocator& allocator) noexcept : marked(allocator) {
    }

    GraphNodeMark Mark(Guid node) const noexcept override {
        ++asked;
        return marked.Contains(node) ? GraphNodeMark{.icon = Eye,
                                                     .color = ui::ColorRef::Specified(EyeColor),
                                                     .opacity = opacity}
                                     : GraphNodeMark{};
    }

    void Press(Guid node) noexcept override {
        ++presses;
        pressed = node;
        if (removesOnPress) {
            (void)marked.Erase(node);
            canvas->RefreshNodeMarks();
        }

        if (detachesOnPress) {
            canvas->SetNodeMarkSource({});
        }
    }

    Text ToolTip(Guid node) const noexcept override {
        (void)node;
        return Text::FromValue(tip);
    }

    HashSet<Guid> marked;
    GraphCanvas* canvas = nullptr;
    mutable uint32 asked = 0;
    uint32 presses = 0;
    Guid pressed;
    StringView tip = "Hide";
    float opacity = 0.5f;
    bool removesOnPress = false;
    bool detachesOnPress = false;
};

struct MarkBench : LinkedBench {
    bool Begin() noexcept {
        auto made = SharedPtr<MarkProbe>::TryMake(bench.env.allocator, bench.env.allocator);
        if (!made || !Start()) {
            return false;
        }

        probe = made.Value();
        probe->canvas = bench.canvas.Get();
        Canvas().SetNodeMarkSource(SharedPtr<GraphNodeMarkSource>(probe));
        return bench.Paint();
    }

    bool Mark(Guid node) noexcept {
        if (!probe->marked.Add(Guid(node))) {
            return false;
        }

        Canvas().RefreshNodeMarks();
        return bench.Paint();
    }

    bool IsShown(Guid node) noexcept {
        return Canvas().NodeMarkBounds(node).HasValue();
    }

    // 노드의 왼쪽 위 모서리(패널)다.
    Vec2 Corner(Guid node) noexcept {
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        return bounds ? Canvas().View().GraphToPanel(bounds->min) : Vec2{-1, -1};
    }

    // 표시 안이고 노드 상자의 밖인 점이다.
    Vec2 Outside(Guid node) noexcept {
        const float inset = HalfMark * 0.5f * Canvas().View().Zoom();
        return Corner(node) - Vec2{inset, inset};
    }

    bool RightClick(Vec2 at) noexcept {
        return bench.Pointer(ui::PointerEventType::Down, at, input::MouseButton::Right) &&
               bench.Pointer(ui::PointerEventType::Up, at, input::MouseButton::Right) &&
               bench.Paint();
    }

    bool MoveNodeView(Vec2 graphCornerAtPanel, Guid node) noexcept {
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        if (!bounds) {
            return false;
        }

        GraphViewTransform view = Canvas().View();
        view.Pan(graphCornerAtPanel - view.GraphToPanel(bounds->min));
        Canvas().SetView(view);
        return bench.Paint();
    }

    SharedPtr<MarkProbe> probe;
};

} // namespace

// 가운데가 노드의 왼쪽 위 모서리이고 배율을 따른다. 상세 등급이 낮아도 보인다.
TEST(GraphView_NodeMarkPlacement) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA) && bench.Mark(Entry));
    CHECK(bench.IsShown(StateA) && bench.IsShown(Entry) && !bench.IsShown(StateB));
    for (const float zoom : {1.0f, 0.1f}) {
        GraphViewTransform view = bench.Canvas().View();
        view.SetZoomAmount(zoom);
        view.SetCenter(PlaceA, CanvasViewport);
        bench.Canvas().SetView(view);
        REQUIRE(bench.bench.Paint() && bench.IsShown(StateA));
        const Box2<float> box = *bench.Canvas().NodeMarkBounds(StateA);
        const float side = GraphNodeMarkSize * bench.Canvas().View().Zoom();
        CHECK(Near(box.Center(), bench.Corner(StateA)));
        CHECK(Near(box.max - box.min, Vec2{side, side}));
    }
}

TEST(GraphView_NodeMarkPaints) {
    SystemAllocator allocator;
    GraphNodeMarkLayer layer(allocator);
    REQUIRE(layer.Arrange(ui::Geometry::Root(CanvasViewport, {})));
    const Guid node = StateA;
    REQUIRE(layer.Placements().TryPushBack(
        {.node = node,
         .mark = {.icon = Eye, .color = ui::ColorRef::Specified(EyeColor), .opacity = 0.5f},
         .corner = Vec2{100.0f, 60.0f}}));
    layer.Commit(GraphViewTransform{});
    ui::PaintList list(allocator);
    GraphViewTestIconProbe icons;
    list.SetVectorImageResolver(&icons);
    REQUIRE(layer.OnPaint(list, 0) && list.Boxes().Size() == 1);
    const ui::PaintBox& box = list.Boxes()[0];
    CHECK(icons.lastKey == Eye);
    CHECK(math::Abs(box.color.a - 0.5f) <= Tolerance &&
          math::Abs(box.color.g - EyeColor.g) <= Tolerance);
}

// 화면 둘레에 처음 보일 때와 다시 물으라고 한 때만 묻는다.
TEST(GraphView_NodeMarkAsksOnlyWhenNeeded) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA));
    const uint32 asked = bench.probe->asked;
    REQUIRE(bench.bench.Paint() && bench.Move(LinkedEmptyPoint));
    CHECK(bench.probe->asked == asked);

    // 화면 밖에서 바뀐 것은 돌아올 때 묻는다.
    GraphViewTransform home = bench.Canvas().View();
    GraphViewTransform away = home;
    away.Pan(Vec2{-4000.0f, 0.0f});
    bench.Canvas().SetView(away);
    REQUIRE(bench.bench.Paint() && !bench.IsShown(StateA));
    CHECK(bench.probe->asked == asked);
    (void)bench.probe->marked.Erase(StateA);
    bench.Canvas().RefreshNodeMarks();
    REQUIRE(bench.bench.Paint());
    CHECK(bench.probe->asked == asked);
    bench.Canvas().SetView(home);
    REQUIRE(bench.bench.Paint());
    CHECK(bench.probe->asked > asked && !bench.IsShown(StateA));
}

// 노드는 화면 밖이고 표시만 걸친다.
TEST(GraphView_NodeMarkReachesIntoTheScreen) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA));
    constexpr float JustOutside = HalfMark * 0.5f;
    REQUIRE(bench.MoveNodeView({CanvasViewport.x + JustOutside, 200.0f}, StateA));
    CHECK(bench.IsShown(StateA));
    CHECK(bench.Click({CanvasViewport.x - 1.0f, 200.0f}) && bench.probe->pressed == StateA);
    REQUIRE(bench.MoveNodeView({200.0f, CanvasViewport.y + JustOutside}, StateA));
    CHECK(bench.IsShown(StateA));
    REQUIRE(bench.MoveNodeView({CanvasViewport.x + GraphNodeMarkSize, 200.0f}, StateA));
    CHECK(!bench.IsShown(StateA));
}

// 다른 노드가 모서리를 가리면 표시가 없다. 앞의 노드는 그대로다.
TEST(GraphView_NodeMarkHidesUnderNodes) {
    constexpr Guid Under = Id(220);
    constexpr Guid Over = Id(221);
    MarkBench bench;
    // 같은 층에서는 id가 큰 쪽이 앞이다.
    REQUIRE(bench.AddNode(Under, bench.state, {600, 100}) &&
            bench.AddNode(Over, bench.state, {590, 90}));
    REQUIRE(bench.Begin() && bench.Mark(Under) && bench.Mark(Over));
    CHECK(!bench.IsShown(Under) && bench.IsShown(Over));
    // 고르면 앞으로 온다.
    bench.Canvas().SetSelection(Span<const Guid>(&Under, 1));
    REQUIRE(bench.bench.Paint());
    CHECK(bench.IsShown(Under));
}

// 고르거나 끌지 않고, 같은 표시 위에서 놓을 때 한 번 누른다.
TEST(GraphView_NodeMarkPress) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA) && bench.Mark(StateB));
    const Vec2 mark = bench.Outside(StateA);
    REQUIRE(bench.Down(mark));
    CHECK(bench.probe->presses == 0);
    REQUIRE(bench.Up(mark));
    CHECK(bench.probe->presses == 1 && bench.probe->pressed == StateA);
    CHECK(bench.Canvas().Selection().IsEmpty());

    // 노드의 안쪽 4분의 1도 표시다.
    REQUIRE(bench.Click(bench.Corner(StateA) + Vec2{2.0f, 2.0f}));
    CHECK(bench.probe->presses == 2 && bench.Canvas().Selection().IsEmpty());

    // 밖이나 다른 표시에서 놓으면 아무 일도 없다. 노드도 옮기지 않는다.
    const Optional<Vec2> stored = bench.Stored(StateA);
    REQUIRE(bench.Drag(mark, LinkedEmptyPoint) && bench.Drag(mark, bench.Outside(StateB)));
    CHECK(bench.probe->presses == 2 && bench.Stored(StateA) == stored);
    // 나갔다가 돌아오면 누른다.
    REQUIRE(bench.Down(mark) && bench.Move(LinkedEmptyPoint) && bench.Move(mark) && bench.Up(mark));
    CHECK(bench.probe->presses == 3);
    // 표시의 옆은 빈 자리다.
    REQUIRE(bench.Click(bench.Corner(StateA) - Vec2{GraphNodeMarkSize, GraphNodeMarkSize}));
    CHECK(bench.probe->presses == 3);
    // 두 번 눌러도 누름 둘이다.
    REQUIRE(bench.Click(mark) && bench.Click(mark, 2));
    CHECK(bench.probe->presses == 5);
}

// 누름의 처리기가 표시를 바꾸거나 자기를 떼어도 된다.
TEST(GraphView_NodeMarkPressMayChangeMarks) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA) && bench.Mark(StateB));
    bench.probe->removesOnPress = true;
    REQUIRE(bench.Click(bench.Outside(StateA)));
    CHECK(bench.probe->presses == 1 && !bench.IsShown(StateA) && bench.IsShown(StateB));
    bench.probe->detachesOnPress = true;
    REQUIRE(bench.Click(bench.Outside(StateB)) && bench.bench.Paint());
    CHECK(bench.probe->presses == 2 && !bench.IsShown(StateB));
}

TEST(GraphView_NodeMarkDropsLostPresses) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA) && bench.Mark(StateB) && bench.Mark(Lone));
    // 누르고 있는 동안 처리기를 뗐다.
    const Vec2 first = bench.Outside(StateA);
    REQUIRE(bench.Down(first));
    bench.Canvas().SetNodeMarkSource({});
    REQUIRE(bench.bench.Paint() && bench.Up(first));
    CHECK(bench.probe->presses == 0 && !bench.IsShown(StateA));
    bench.Canvas().SetNodeMarkSource(SharedPtr<GraphNodeMarkSource>(bench.probe));
    REQUIRE(bench.bench.Paint() && bench.IsShown(StateA));

    // 누르고 있는 동안 노드가 사라졌다.
    const Vec2 lone = bench.Outside(Lone);
    REQUIRE(bench.Down(lone));
    GraphCommandList commands(bench.bench.env.allocator);
    REQUIRE(commands.RemoveNodes(SampleMain, Span<const Guid>(&Lone, 1)) &&
            bench.bench.model->Execute(commands, Text::FromValue("Remove")).IsSuccess());
    REQUIRE(bench.Up(lone));
    CHECK(bench.probe->presses == 0 && !bench.IsShown(Lone));

    // 다음 누름은 평소와 같다.
    REQUIRE(bench.Click(bench.Outside(StateB)));
    CHECK(bench.probe->presses == 1 && bench.probe->pressed == StateB);
}

// 오른쪽 단추의 메뉴는 노드의 것이고, 휠은 확대한다.
TEST(GraphView_NodeMarkIsPartOfTheNode) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA));
    const Vec2 mark = bench.Outside(StateA);
    REQUIRE(bench.RightClick(mark));
    CHECK(bench.bench.menus == 1 && bench.bench.menuKind == GraphContextMenuKind::Node);
    CHECK(bench.Canvas().Selection().Contains(StateA) && bench.probe->presses == 0);

    REQUIRE(bench.Move(mark));
    CHECK(bench.Node(StateA)->Hovered());
    REQUIRE(bench.Move(LinkedEmptyPoint));
    CHECK(!bench.Node(StateA)->Hovered());

    const float zoom = bench.Canvas().View().Zoom();
    REQUIRE(bench.bench.Wheel(mark, -1.0f) && bench.bench.Paint());
    CHECK(bench.Canvas().View().Zoom() < zoom);
}

// 표시 위로 연결을 끌면 그 아래의 것이 대상이다.
TEST(GraphView_NodeMarkIsNoConnectTarget) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateB));
    const Vec2 mark = bench.Outside(StateB);
    CHECK(bench.Canvas().HitTestGraph(mark).kind != editor::GraphHitKind::Node);
    const usize edges = bench.EdgeCount();
    REQUIRE(bench.Drag(bench.Border(Lone), mark));
    CHECK(bench.EdgeCount() == edges && bench.probe->presses == 0);
}

TEST(GraphView_NodeMarkWorksWhenReadOnly) {
    MarkBench bench;
    REQUIRE(bench.AddLateNode() && bench.Begin() && bench.MakeReadOnly() && bench.Mark(StateA));
    REQUIRE(bench.Canvas().IsReadOnly() && bench.Click(bench.Outside(StateA)));
    CHECK(bench.probe->presses == 1);
}

TEST(GraphView_NodeMarkToolTip) {
    MarkBench bench;
    REQUIRE(bench.Begin() && bench.Mark(StateA) &&
            bench.bench.app.SetToolTipTiming(ToolTipDelay, 0.0));
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Move(bench.Outside(StateA)));
    CHECK(canvas.HasToolTip());
    CHECK(canvas.MakeToolTip());
    // 나가면 없다.
    REQUIRE(bench.Move(LinkedEmptyPoint));
    CHECK(!canvas.HasToolTip());
    // 빈 글이면 달지 않는다.
    bench.probe->tip = {};
    REQUIRE(bench.Move(bench.Outside(StateA)));
    CHECK(!canvas.HasToolTip());
    bench.probe->tip = "Show";
    canvas.RefreshNodeMarks();
    CHECK(canvas.HasToolTip());
    // 머무는 동안 표시가 없어지면 툴팁도 없다.
    (void)bench.probe->marked.Erase(StateA);
    canvas.RefreshNodeMarks();
    REQUIRE(bench.bench.Paint());
    CHECK(!canvas.HasToolTip());
}

// 접은 고급 핀이나 상자 노드가 있는 문서에서도, 그래프를 옮겨도 노드의 것을 따른다.
TEST(GraphView_NodeMarkFollowsTheGraph) {
    editor::test::CanvasBench bench;
    REQUIRE(bench.Make());
    auto probe = SharedPtr<MarkProbe>::TryMake(bench.env.allocator, bench.env.allocator);
    REQUIRE(probe && probe.Value()->marked.Add(Guid(SampleAdd)));
    GraphCanvas& canvas = *bench.canvas;
    probe.Value()->canvas = &canvas;
    canvas.SetNodeMarkSource(SharedPtr<GraphNodeMarkSource>(probe.Value()));
    REQUIRE(canvas.JumpToNode(SampleAdd) && bench.Paint());
    CHECK(canvas.NodeMarkBounds(SampleAdd));
    REQUIRE(canvas.SetGraph(SampleCollapsed) && bench.Paint());
    CHECK(!canvas.NodeMarkBounds(SampleAdd));
    REQUIRE(canvas.SetGraph(SampleMain) && canvas.JumpToNode(SampleAdd) && bench.Paint());
    CHECK(canvas.NodeMarkBounds(SampleAdd));
}

} // namespace graph_node_mark_tests_file
