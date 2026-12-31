#include "GraphLinkedNodeTestBench.h"
#include "GraphViewTestIconProbe.h"
#include "GraphViewTestLogs.h"
#include "../Private/GraphArrowLayer.h"
#include "../Private/GraphCaptionLayer.h"

#include <Base/InitializerList.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeActivitySource.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/InvalidationReason.h>
#include <UiCore/PaintList.h>

// 도는 그래프를 노드에 보이는 시험이다(Docs/Design/NodeGraph 11.4.24절 GD-V178, GD-V179, GD-V181).

using namespace rocks;

namespace graph_node_activity_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::GraphArrowEntry;
using editor::GraphCanvas;
using editor::GraphCaptionElement;
using editor::GraphFadedOpacity;
using editor::GraphIdleNodeOpacity;
using editor::GraphNodeActivity;
using editor::GraphNodeActivityKind;
using editor::GraphNodeActivitySource;
using editor::GraphNodeElement;
using editor::GraphViewTransform;
using editor::test::GraphViewTestIconProbe;
using editor::test::GraphViewTestLogs;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr float HalfLevel = 0.5f;
constexpr uint32 FirstCaption = 7;
constexpr uint32 SecondCaption = 8;
// 대역 글꼴은 글자마다 6이라 280보다 넓다.
constexpr StringView WideText = "A running state with a very long line that does not fit above it";
constexpr StringView TallText = "1\n2\n3\n4\n5\n6\n7\n8";
constexpr StringView CaptionWarning =
    "The running state of graph node {Node} could not be written above it ({Error})";

bool Near(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

bool Near(LinearColor actual, LinearColor expected) noexcept {
    return Near(actual.r, expected.r) && Near(actual.g, expected.g) && Near(actual.b, expected.b) &&
           Near(actual.a, expected.a);
}

GraphNodeActivity Running(float level, uint32 caption = 0) noexcept {
    return {
        .kind = GraphNodeActivityKind::Running, .level = level, .progress = {}, .caption = caption};
}

GraphNodeActivity Idle() noexcept {
    return {.kind = GraphNodeActivityKind::Idle, .level = 0.0f, .progress = {}, .caption = 0};
}

// 시험이 노드마다 상태를 정한다. 물은 횟수를 센다.
class ActivityProbe final : public GraphNodeActivitySource {
public:
    explicit ActivityProbe(Allocator& allocator) noexcept : states_(allocator) {
    }

    bool Set(Guid node, const GraphNodeActivity& activity) noexcept {
        if (GraphNodeActivity* state = states_.Find(node)) {
            *state = activity;
            return true;
        }

        return static_cast<bool>(states_.Insert(Guid(node), GraphNodeActivity(activity)));
    }

    GraphNodeActivity Activity(const GraphNode& node) const noexcept override {
        ++asked;
        const GraphNodeActivity* state = states_.Find(node.id);
        return state != nullptr ? *state : GraphNodeActivity{};
    }

    Result<Text> Caption(Guid node, uint32 caption) const noexcept override {
        (void)node;
        ++captions;
        lastCaption = caption;
        return fails ? Result<Text>::Failure(ErrorCode::NotReady)
                     : Result<Text>::Success(Text::FromValue(text));
    }

    mutable uint32 asked = 0;
    mutable uint32 captions = 0;
    mutable uint32 lastCaption = 0;
    StringView text = "Running";
    bool fails = false;

private:
    HashMap<Guid, GraphNodeActivity> states_;
};

struct ActivityBench : LinkedBench {
    bool Begin() noexcept {
        auto made = SharedPtr<ActivityProbe>::TryMake(bench.env.allocator, bench.env.allocator);
        if (!made || !Start()) {
            return false;
        }

        probe = made.Value();
        Canvas().SetNodeActivitySource(SharedPtr<GraphNodeActivitySource>(probe));
        return bench.Paint();
    }

    bool Refresh() noexcept {
        Canvas().RefreshNodeActivity();
        return bench.Paint();
    }

    bool Show(Guid node, const GraphNodeActivity& activity) noexcept {
        return probe->Set(node, activity) && Refresh();
    }

    float Opacity(Guid node) noexcept {
        const GraphNodeElement* element = Node(node);
        return element != nullptr ? element->GetRenderOpacity() : -1.0f;
    }

    const GraphCaptionElement* Caption(Guid node) noexcept {
        return Canvas().CaptionLayer()->FindShown(node);
    }

    // 화면에 놓인 글 상자(패널)다. 글이 없으면 비었다.
    Optional<Box2<float>> CaptionBox(Guid node) noexcept {
        const GraphCaptionElement* caption = Caption(node);
        if (caption == nullptr) {
            return {};
        }

        const ui::Geometry& geometry = caption->GetGeometry();
        return Box2<float>(geometry.render.Apply({0.0f, 0.0f}),
                           geometry.render.Apply(geometry.size));
    }

    // 노드의 위 가운데(패널)다.
    Vec2 Top(Guid node) noexcept {
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        return bounds ? Canvas().View().GraphToPanel({bounds->Center().x, bounds->min.y})
                      : Vec2{-1, -1};
    }

    SharedPtr<ActivityProbe> probe;
};

// element가 color인 상자를 그렸는가다.
bool PaintsBox(const GraphNodeElement& element, LinearColor color, Allocator& allocator) noexcept {
    ui::PaintList list(allocator);
    GraphViewTestIconProbe icons;
    list.SetVectorImageResolver(&icons);
    if (!element.OnPaint(list, 0)) {
        return false;
    }

    for (const ui::PaintBox& box : list.Boxes()) {
        if (Near(box.color, color)) {
            return true;
        }
    }

    return false;
}

// 연결 노드 둘레의 호다. 자리는 첫 점에서 잰다.
struct PaintedArc {
    usize points = 0;
    Vec2 end{};
};

// element가 그린 두께 thickness의 선이다. 없으면 비었다.
Optional<PaintedArc> PaintedProgress(const GraphNodeElement& element, float thickness,
                                     Allocator& allocator) noexcept {
    ui::PaintList list(allocator);
    GraphViewTestIconProbe icons;
    list.SetVectorImageResolver(&icons);
    if (!element.OnPaint(list, 0)) {
        return {};
    }

    for (const ui::PaintBox& box : list.Boxes()) {
        if (box.kind == ui::PaintBoxKind::Lines && Near(box.lineThickness, thickness)) {
            const Span<const ui::PaintPoint> points = list.Points();
            return PaintedArc{.points = box.pointCount,
                              .end = points[box.pointOffset + box.pointCount - 1].position -
                                     points[box.pointOffset].position};
        }
    }

    return {};
}

// 표본 문서의 캔버스다. 연결선이 있는 상자 노드를 본다.
struct SampleActivityBench : editor::test::CanvasBench {
    bool Begin() noexcept {
        auto made = SharedPtr<ActivityProbe>::TryMake(env.allocator, env.allocator);
        if (!made || !Make() || !canvas->JumpToNode(SampleAdd)) {
            return false;
        }

        probe = made.Value();
        canvas->SetNodeActivitySource(SharedPtr<GraphNodeActivitySource>(probe));
        return Paint();
    }

    bool Show(Guid node, const GraphNodeActivity& activity) noexcept {
        if (!probe->Set(node, activity)) {
            return false;
        }

        canvas->RefreshNodeActivity();
        return Paint();
    }

    SharedPtr<ActivityProbe> probe;
};

} // namespace

// 돌지 않는 노드만 흐리다. 모르는 노드와 도는 노드는 평소 밝기다.
TEST(GraphView_NodeActivityOpacity) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    REQUIRE(bench.probe->Set(StateA, Running(HalfLevel)) && bench.Show(StateB, Idle()));
    CHECK(bench.Opacity(StateA) == 1.0f && bench.Opacity(Lone) == 1.0f);
    CHECK(bench.Opacity(StateB) == GraphIdleNodeOpacity);
    CHECK(bench.Canvas().NodeActivity(StateB).kind == GraphNodeActivityKind::Idle);
    CHECK(bench.Node(StateA)->ActivityLevel() == HalfLevel);

    REQUIRE(bench.Show(StateB, Running(1.0f)));
    CHECK(bench.Opacity(StateB) == 1.0f);
}

// 흐리게 하는 까닭이 겹치면 가장 낮은 값 하나를 쓴다. 까닭이 하나씩 없어지면 남은 것으로 돌아간다.
TEST(GraphView_NodeActivityFadesOverlap) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    // 나머지 둘과 구별되는 값이다.
    constexpr float Dimmed = 0.25f;
    editor::GraphNodeStyle style = canvas.NodeStyle();
    style.dimmedNodeAlpha = Dimmed;
    canvas.SetNodeStyle(style);
    REQUIRE(bench.Show(Entry, Idle()));
    const Guid faded[] = {Entry};
    REQUIRE(canvas.SetFadedItems(faded, {}));
    REQUIRE(bench.bench.Paint());
    CHECK(bench.Opacity(Entry) == math::Min(GraphFadedOpacity, GraphIdleNodeOpacity));

    // 상태의 테두리를 끌면 시작점에는 이을 수 없다.
    REQUIRE(bench.Down(bench.Border(StateA)) && bench.Move(LinkedEmptyPoint));
    REQUIRE(bench.Node(Entry)->NodeDimmed());
    CHECK(bench.Opacity(Entry) == Dimmed);
    REQUIRE(bench.Show(Entry, Running(1.0f)));
    CHECK(bench.Opacity(Entry) == Dimmed);
    REQUIRE(bench.Move(bench.Body(Entry)) && bench.Up(bench.Body(Entry)));
    CHECK(bench.Opacity(Entry) == GraphFadedOpacity);
    REQUIRE(canvas.SetFadedItems({}, {}));
    CHECK(bench.Opacity(Entry) == 1.0f);
}

// 이미 흐린 노드를 관련 없는 것으로 두면 투명도는 그대로여도 닿은 선의 색은 바뀐다.
TEST(GraphView_NodeActivityFadesWires) {
    SampleActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = *bench.canvas;
    const GraphEdge edge = MakeEdge(SampleParamA, bench.env.pinValue, SampleAdd, bench.env.pinA);
    REQUIRE(bench.Show(SampleAdd, Idle()));
    const GraphNodeElement* node = canvas.FindNodeElement(SampleAdd);
    const Optional<editor::GraphWireLook> plain = canvas.PaintedWireLook(edge);
    REQUIRE(node != nullptr && plain && node->GetRenderOpacity() == GraphIdleNodeOpacity);

    const Guid faded[] = {SampleAdd};
    REQUIRE(canvas.SetFadedItems(faded, {}) && bench.Paint());
    CHECK(node->GetRenderOpacity() == math::Min(GraphIdleNodeOpacity, GraphFadedOpacity));
    REQUIRE(canvas.PaintedWireLook(edge));
    CHECK(!Near(canvas.PaintedWireLook(edge)->color, plain->color));
    REQUIRE(canvas.SetFadedItems({}, {}) && bench.Paint());
    CHECK(node->GetRenderOpacity() == GraphIdleNodeOpacity);
    REQUIRE(canvas.PaintedWireLook(edge));
    CHECK(Near(canvas.PaintedWireLook(edge)->color, plain->color));
}

// 다른 그래프로 가면 글이 없다. 돌아오면 다시 묻는다.
TEST(GraphView_NodeActivityFollowsGraph) {
    SampleActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = *bench.canvas;
    REQUIRE(bench.Show(SampleAdd, Running(HalfLevel, FirstCaption)));
    REQUIRE(canvas.CaptionLayer()->FindShown(SampleAdd) != nullptr);
    CHECK(bench.probe->captions == 1);
    REQUIRE(canvas.SetGraph(SampleCollapsed) && bench.Paint());
    CHECK(canvas.CaptionLayer()->ShownCount() == 0);
    CHECK(canvas.NodeActivity(SampleAdd).kind == GraphNodeActivityKind::None);

    REQUIRE(canvas.SetGraph(SampleMain) && canvas.JumpToNode(SampleAdd) && bench.Paint());
    CHECK(canvas.NodeActivity(SampleAdd).level == HalfLevel);
    CHECK(canvas.CaptionLayer()->FindShown(SampleAdd) != nullptr && bench.probe->captions == 2);
}

// 처리기를 바꾸면 앞 처리기의 상태가 남지 않는다. 같은 번호의 글도 다시 묻는다.
TEST(GraphView_NodeActivityReplacesSource) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    Allocator& allocator = bench.bench.env.allocator;
    REQUIRE(bench.probe->Set(StateB, Idle()) && bench.Show(StateA, Running(1.0f, FirstCaption)));
    auto other = SharedPtr<ActivityProbe>::TryMake(allocator, allocator);
    REQUIRE(other && other.Value()->Set(StateA, Running(HalfLevel, FirstCaption)));
    other.Value()->text = "Other";
    bench.Canvas().SetNodeActivitySource(SharedPtr<GraphNodeActivitySource>(other.Value()));
    REQUIRE(bench.bench.Paint());
    CHECK(bench.Opacity(StateB) == 1.0f && bench.Node(StateA)->ActivityLevel() == HalfLevel);
    REQUIRE(bench.Caption(StateA) != nullptr);
    CHECK(bench.Caption(StateA)->Label().GetText() == "Other");
}

// 다시 채운 노드는 묻지 않고 상태를 지킨다. 새로 만든 노드에는 그때 묻는다.
TEST(GraphView_NodeActivitySurvivesRefill) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.probe->Set(StateA, Idle()) && bench.Show(StateB, Running(HalfLevel)));
    const uint64 fills = bench.Node(StateA)->FillRevision();
    const uint32 asked = bench.probe->asked;
    Array<GraphDiagnostic> diagnostics(bench.bench.env.allocator);
    GraphDiagnostic diagnostic(bench.bench.env.allocator);
    diagnostic.node = StateA;
    diagnostic.severity = GraphDiagnosticSeverity::Error;
    REQUIRE(diagnostic.message.TryAssign("Broken") && diagnostics.TryPushBack(Move(diagnostic)));
    REQUIRE(canvas.SetDiagnostics(diagnostics.View()) && bench.bench.Paint());
    CHECK(bench.Node(StateA)->FillRevision() > fills);
    CHECK(bench.probe->asked == asked && bench.Opacity(StateA) == GraphIdleNodeOpacity);

    // 모두 다시 만든다. 노드마다 한 번 묻는다.
    canvas.SetPinVisibility(editor::GraphPinVisibility::HideNoConnection);
    REQUIRE(bench.bench.Paint());
    CHECK(bench.probe->asked == asked + bench.NodeCount());
    CHECK(bench.Opacity(StateA) == GraphIdleNodeOpacity);
    CHECK(bench.Node(StateB)->ActivityLevel() == HalfLevel);
}

// 화면 밖에서 바뀐 상태도 돌아왔을 때 맞다.
TEST(GraphView_NodeActivityOffScreen) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Show(StateA, Idle()));
    GraphViewTransform away = canvas.View();
    const GraphViewTransform home = away;
    away.viewOffset = Vec2{100000.0f, 100000.0f};
    canvas.SetView(away);
    REQUIRE(bench.Show(StateA, Running(1.0f)));
    canvas.SetView(home);
    REQUIRE(bench.bench.Paint());
    CHECK(bench.Opacity(StateA) == 1.0f && bench.Node(StateA)->ActivityLevel() == 1.0f);
}

// 범위 밖이거나 비유한 세기는 자르고, 돌지 않는 노드의 세기와 진행은 버린다.
TEST(GraphView_NodeActivityClamps) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    const auto levelOf = [&](float level) noexcept {
        return bench.Show(StateA, Running(level)) ? canvas.NodeActivity(StateA).level : -1.0f;
    };
    CHECK(levelOf(4.0f) == 1.0f && levelOf(-1.0f) == 0.0f);
    CHECK(levelOf(platform::PlatformMath::QuietNaN<float>()) == 0.0f);
    CHECK(levelOf(platform::PlatformMath::Infinity<float>()) == 0.0f);

    GraphNodeActivity link = Running(1.0f);
    link.progress = 3.0f;
    REQUIRE(bench.Show(AToB, link));
    CHECK(canvas.NodeActivity(AToB).progress == Optional<float>(1.0f));
    CHECK(bench.Node(AToB)->ActivityProgress() == Optional<float>(1.0f));
    link.kind = GraphNodeActivityKind::Idle;
    REQUIRE(bench.Show(AToB, link));
    CHECK(canvas.NodeActivity(AToB).level == 0.0f && !canvas.NodeActivity(AToB).progress);
    CHECK(canvas.NodeActivity(Id(999)).kind == GraphNodeActivityKind::None);
}

// 처리기를 떼면 투명도, 세기, 글, 화살표가 모두 평소 모양이다.
TEST(GraphView_NodeActivityDetaches) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.probe->Set(StateA, Running(1.0f, FirstCaption)) &&
            bench.probe->Set(AToB, Running(1.0f)) && bench.Show(StateB, Idle()));
    REQUIRE(bench.Caption(StateA) != nullptr);
    canvas.SetNodeActivitySource({});
    REQUIRE(bench.bench.Paint());
    CHECK(bench.Opacity(StateB) == 1.0f && bench.Node(StateA)->ActivityLevel() == 0.0f);
    CHECK(canvas.CaptionLayer()->ShownCount() == 0);
    const GraphArrowEntry* arrow = canvas.ArrowLayer()->FindArrow(StateA, StateB, true);
    REQUIRE(arrow != nullptr && arrow->painted);
    CHECK(arrow->activity == 0.0f && *arrow->painted == canvas.NodeStyle().titleTextColor);
    const uint32 asked = bench.probe->asked;
    REQUIRE(bench.Refresh());
    CHECK(bench.probe->asked == asked);
}

// 테두리 노드는 테두리와 본문, 연결 노드는 원이 세기만큼 활동의 색에 가까워진다. 올린 것과 강조한
// 것이 먼저다.
TEST(GraphView_NodeActivityPaint) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    Allocator& allocator = bench.bench.env.allocator;
    const auto& style = bench.Canvas().NodeStyle();
    REQUIRE(bench.probe->Set(AToB, Running(1.0f)) && bench.Show(StateA, Running(HalfLevel)));
    const LinearColor border =
        LinearColor::Lerp(style.borderNodeColor, style.activityColor, HalfLevel);
    const LinearColor body =
        LinearColor::Lerp(style.titleBackgroundColor, style.activityBodyColor, HalfLevel);
    CHECK(PaintsBox(*bench.Node(StateA), border, allocator));
    CHECK(PaintsBox(*bench.Node(StateA), body, allocator));
    CHECK(PaintsBox(*bench.Node(StateB), style.borderNodeColor, allocator));
    CHECK(PaintsBox(*bench.Node(AToB), style.activityColor, allocator));

    REQUIRE(bench.Move(bench.Border(StateA)));
    CHECK(PaintsBox(*bench.Node(StateA), style.borderNodeHoverColor, allocator));
    CHECK(!PaintsBox(*bench.Node(StateA), border, allocator));
    CHECK(PaintsBox(*bench.Node(StateA), body, allocator));
    // 출발 노드를 올렸으므로 그 연결 노드가 강조색이다.
    CHECK(bench.Node(AToB)->LinkLit());
    CHECK(PaintsBox(*bench.Node(AToB), style.selectionColor, allocator));
    CHECK(!PaintsBox(*bench.Node(AToB), style.activityColor, allocator));
}

// 진행은 연결 노드 둘레의 호다. 위에서 시작해 시계 방향으로 돈다. 없거나 0이면 그리지 않는다.
TEST(GraphView_NodeActivityProgressArc) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    Allocator& allocator = bench.bench.env.allocator;
    const float width = bench.Canvas().NodeStyle().linkProgressWidth;
    REQUIRE(bench.Show(AToB, Running(1.0f)));
    CHECK(!PaintedProgress(*bench.Node(AToB), width, allocator));
    GraphNodeActivity activity = Running(1.0f);
    activity.progress = 0.0f;
    REQUIRE(bench.Show(AToB, activity));
    CHECK(!PaintedProgress(*bench.Node(AToB), width, allocator));

    activity.progress = 0.25f;
    REQUIRE(bench.Show(AToB, activity));
    const Optional<PaintedArc> quarter = PaintedProgress(*bench.Node(AToB), width, allocator);
    REQUIRE(quarter);
    CHECK(quarter->end.x > 0.0f && Near(quarter->end.x, quarter->end.y));
    activity.progress = 1.0f;
    REQUIRE(bench.Show(AToB, activity));
    const Optional<PaintedArc> whole = PaintedProgress(*bench.Node(AToB), width, allocator);
    REQUIRE(whole);
    CHECK(whole->points > quarter->points);
    CHECK(Near(whole->end.x, 0.0f) && Near(whole->end.y, 0.0f));
}

// 화살표는 자기 연결 노드 가운데 가장 센 것의 색이다. 나란한 화살표는 그대로이고, 고른 화살표는
// 강조색이다.
TEST(GraphView_ArrowActivity) {
    constexpr Guid secondLink = Id(220);
    ActivityBench bench;
    REQUIRE(bench.AddNode(secondLink, bench.link, PlaceStale) &&
            bench.AddEdge(StateA, secondLink) && bench.AddEdge(secondLink, StateB));
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    const auto& style = canvas.NodeStyle();
    const GraphArrowEntry* forward = canvas.ArrowLayer()->FindArrow(StateA, StateB, true);
    const GraphArrowEntry* back = canvas.ArrowLayer()->FindArrow(StateB, StateA, true);
    REQUIRE(forward != nullptr && back != nullptr && forward->links.Size() == 2);
    REQUIRE(bench.Show(secondLink, Running(HalfLevel)));
    REQUIRE(forward->painted && back->painted);
    CHECK(Near(*forward->painted,
               LinearColor::Lerp(style.titleTextColor, style.activityColor, HalfLevel)));
    CHECK(*back->painted == style.titleTextColor);
    REQUIRE(bench.Show(AToB, Running(1.0f)));
    CHECK(Near(*forward->painted, style.activityColor));

    const Guid selected[] = {AToB};
    canvas.SetSelection(selected);
    REQUIRE(bench.bench.Paint());
    forward = canvas.ArrowLayer()->FindArrow(StateA, StateB, true);
    REQUIRE(forward != nullptr && forward->painted);
    CHECK(*forward->painted == style.selectionColor);
    canvas.SetSelection({});
    REQUIRE(bench.bench.Paint());
    CHECK(Near(*forward->painted, style.activityColor));
    REQUIRE(bench.probe->Set(secondLink, {}) && bench.Show(AToB, {}));
    CHECK(*forward->painted == style.titleTextColor);
}

// 연결 노드가 화면 밖이어도 화살표는 활동의 색이다.
TEST(GraphView_ArrowActivityOffScreenLink) {
    // 상태 B의 왼쪽 끝만 화면에 남긴다.
    constexpr float ShownWidth = 60.0f;
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    GraphViewTransform view = canvas.View();
    view.viewOffset.x = PlaceB.x - ShownWidth;
    canvas.SetView(view);
    REQUIRE(bench.Show(AToB, Running(1.0f)));
    REQUIRE(!canvas.IsNodeInView(AToB));
    const GraphArrowEntry* arrow = canvas.ArrowLayer()->FindArrow(StateA, StateB, true);
    REQUIRE(arrow != nullptr && arrow->painted);
    CHECK(Near(*arrow->painted, canvas.NodeStyle().activityColor));
}

// 글은 노드의 위 가운데에 있다. 같은 번호면 다시 묻거나 짓지 않고, 글만 바뀌면 노드와 선은 다시
// 놓지 않는다.
TEST(GraphView_NodeCaptions) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    CHECK(canvas.CaptionLayer()->ShownCount() == 0);
    REQUIRE(bench.Show(StateA, Running(HalfLevel, FirstCaption)));
    REQUIRE(bench.Caption(StateA) != nullptr);
    CHECK(canvas.CaptionLayer()->ShownCount() == 1);
    CHECK(bench.Caption(StateA)->Label().GetText() == "Running");
    CHECK(bench.probe->captions == 1 && bench.probe->lastCaption == FirstCaption);
    const Optional<Box2<float>> box = bench.CaptionBox(StateA);
    REQUIRE(box);
    CHECK(Near(box->Center().x, bench.Top(StateA).x));
    CHECK(Near(box->max.y, bench.Top(StateA).y - canvas.NodeStyle().bubbleGap));
    CHECK(Near(bench.Caption(StateA)->Fill(),
               LinearColor::Lerp(canvas.NodeStyle().bubbleColor, canvas.NodeStyle().activityColor,
                                 HalfLevel)));

    // 세기만 바뀌면 글은 그대로다.
    const uint32 shapes = bench.bench.shaper->ShapeCount();
    REQUIRE(bench.Show(StateA, Running(1.0f, FirstCaption)));
    CHECK(bench.probe->captions == 1 && bench.bench.shaper->ShapeCount() == shapes);
    CHECK(Near(bench.Caption(StateA)->Fill(), canvas.NodeStyle().activityColor));

    const uint64 fills = bench.Node(StateA)->FillRevision();
    const uint64 places = canvas.WirePlaceCount();
    bench.probe->text = "Next";
    REQUIRE(bench.Show(StateA, Running(1.0f, SecondCaption)));
    CHECK(bench.Caption(StateA)->Label().GetText() == "Next");
    CHECK(bench.probe->captions == 2 && bench.bench.shaper->ShapeCount() == shapes + 1);
    CHECK(bench.Node(StateA)->FillRevision() == fills && canvas.WirePlaceCount() == places);

    // 글의 투명도는 노드와 같다.
    GraphNodeActivity idle = Idle();
    idle.caption = SecondCaption;
    REQUIRE(bench.Show(StateA, idle));
    CHECK(bench.Caption(StateA)->GetRenderOpacity() == GraphIdleNodeOpacity);

    REQUIRE(bench.Show(StateA, Running(1.0f)));
    CHECK(canvas.CaptionLayer()->ShownCount() == 0);
}

// 글이 바뀌어도 한 번만 놓는다. 보이지 않는 글의 번호는 다시 놓게 하지 않는다.
TEST(GraphView_NodeCaptionsArrangeOnce) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    const auto count = [&](ui::InvalidationReason reason) noexcept {
        return bench.bench.app.Invalidations().Of(reason);
    };
    REQUIRE(bench.Show(StateA, Running(1.0f, FirstCaption)) && bench.bench.Paint());
    bench.probe->text = "Longer than before";
    REQUIRE(bench.probe->Set(StateA, Running(1.0f, SecondCaption)));
    canvas.RefreshNodeActivity();
    // 글은 배치 앞에서 바뀌었다. 배치 안에서는 다시 재라고 하지 않는다.
    CHECK(bench.probe->captions == 2);
    const uint64 layouts = count(ui::InvalidationReason::Layout);
    REQUIRE(bench.bench.Paint());
    CHECK(count(ui::InvalidationReason::Layout) == layouts);
    CHECK(bench.Caption(StateA)->Label().GetText() == "Longer than before");

    GraphViewTransform distant = canvas.View();
    distant.zoomLevel = 0;
    canvas.SetView(distant);
    REQUIRE(bench.bench.Paint());
    REQUIRE(bench.probe->Set(StateA, Running(1.0f, FirstCaption)));
    const uint64 arranges = count(ui::InvalidationReason::Arrangement);
    canvas.RefreshNodeActivity();
    CHECK(count(ui::InvalidationReason::Arrangement) == arranges);
    CHECK(bench.probe->captions == 2);
}

// 메모가 있으면 그 위에 놓인다.
TEST(GraphView_NodeCaptionsAboveBubbles) {
    ActivityBench bench;
    NodeLayout& layout = bench.bench.sample.layout.graphs[0].nodes[0];
    const Guid node = layout.node;
    REQUIRE(layout.bubble.TryAssign("A note"));
    layout.bubbleVisible = true;
    REQUIRE(bench.Begin());
    REQUIRE(bench.Show(node, Running(1.0f, FirstCaption)));
    const Optional<Box2<float>> box = bench.CaptionBox(node);
    REQUIRE(box && bench.Node(node)->PaintOverhang().top > 0.0f);
    CHECK(Near(box->max.y, bench.Top(node).y - bench.Node(node)->PaintOverhang().top -
                               bench.Canvas().NodeStyle().bubbleGap));
}

// 여섯 줄과 폭 280까지다.
TEST(GraphView_NodeCaptionLimits) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    const float pad = bench.Canvas().NodeStyle().bubblePadding * 2.0f;
    bench.probe->text = WideText;
    REQUIRE(bench.Show(StateB, Running(1.0f, FirstCaption)));
    REQUIRE(bench.CaptionBox(StateB));
    CHECK(Near(bench.CaptionBox(StateB)->Size().x, editor::GraphCaptionMaxWidth + pad));
    const float line = bench.CaptionBox(StateB)->Size().y - pad;

    bench.probe->text = TallText;
    REQUIRE(bench.Show(StateB, Running(1.0f, SecondCaption)));
    REQUIRE(bench.CaptionBox(StateB));
    CHECK(Near(bench.CaptionBox(StateB)->Size().y - pad, line * editor::GraphCaptionMaxLines));
}

// 노드가 화면 바로 아래에 있어도 글은 보인다. 글까지 벗어나면 그리지 않는다.
TEST(GraphView_NodeCaptionBelowScreen) {
    // 노드의 그림자보다 멀고 글의 높이보다 가깝다.
    constexpr float BelowScreen = 10.0f;
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Show(StateA, Running(1.0f, FirstCaption)));
    const float height = bench.CaptionBox(StateA)->Size().y;
    GraphViewTransform view;
    view.viewOffset = Vec2{0.0f, PlaceA.y - editor::test::CanvasViewport.y - BelowScreen};
    canvas.SetView(view);
    REQUIRE(bench.bench.Paint());
    CHECK(!canvas.IsNodeInView(StateA) && bench.Caption(StateA) != nullptr);
    view.viewOffset.y -= height + canvas.NodeStyle().bubbleGap;
    canvas.SetView(view);
    REQUIRE(bench.bench.Paint());
    CHECK(bench.Caption(StateA) == nullptr);
    CHECK(bench.probe->captions == 1);
}

// 상세 등급이 낮으면 글이 없다. 노드를 끌면 따라간다.
TEST(GraphView_NodeCaptionFollows) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Show(StateB, Running(1.0f, FirstCaption)));
    const Optional<Box2<float>> before = bench.CaptionBox(StateB);
    REQUIRE(before);
    const Vec2 grab = bench.Body(StateB);
    REQUIRE(bench.Drag(grab, grab + Vec2{0.0f, 64.0f}));
    const Optional<Box2<float>> after = bench.CaptionBox(StateB);
    REQUIRE(after);
    CHECK(after->min.y > before->min.y);
    CHECK(Near(after->max.y, bench.Top(StateB).y - canvas.NodeStyle().bubbleGap));

    GraphViewTransform distant = canvas.View();
    distant.zoomLevel = 0;
    canvas.SetView(distant);
    REQUIRE(bench.bench.Paint());
    CHECK(canvas.CaptionLayer()->ShownCount() == 0);
}

// 글을 짓지 못하면 한 번 알리고, 번호가 바뀔 때까지 다시 묻지 않는다.
TEST(GraphView_NodeCaptionFailure) {
    ActivityBench bench;
    REQUIRE(bench.Begin());
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    bench.probe->fails = true;
    REQUIRE(bench.Show(StateA, Running(1.0f, FirstCaption)));
    REQUIRE(bench.Refresh() && bench.bench.Paint());
    CHECK(bench.Caption(StateA) == nullptr && bench.probe->captions == 1);
    CHECK(logs.Count(LogLevel::Warning, CaptionWarning) == 1);
    bench.probe->fails = false;
    REQUIRE(bench.Show(StateA, Running(1.0f, SecondCaption)));
    CHECK(bench.Caption(StateA) != nullptr);
}

} // namespace graph_node_activity_tests_file
