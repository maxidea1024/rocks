#include "GraphCanvasTestBench.h"
#include "GraphForwardingModel.h"

#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>

// 캔버스에 끌어 놓기와 호스트 패널이 쓰는 함수 시험이다(Docs/Design/NodeGraph 11.4.3절): 놓을 자리
// (빈 곳·핀·노드 몸통), 벗어남, 읽기 전용, 처리기를 뗀 뒤, ShowNodes(하나·여럿·다른 그래프),
// SetMenuTypeFilter.

using namespace rocks;

namespace graph_canvas_drop_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphDropSpot;
using editor::GraphPinRef;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using editor::test::GraphForwardingModel;

namespace {

// 노드와 연결선이 없는 자리다(표본 노드는 x 100–210에 모여 있다).
constexpr Vec2 EmptyPoint{700, 500};

// 처리기가 받은 것을 적는다.
struct DropLog {
    editor::GraphDropHandler Handler() noexcept {
        return {.over = Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)>::
                    CreateLambda([this](const GraphDropSpot& at, const ui::DragEvent&) noexcept {
                        ++overs;
                        spot = at;
                        return ui::DragOverReply::Accept;
                    }),
                .drop = Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
                    [this](const GraphDropSpot& at, const ui::DragEvent&) noexcept {
                        ++drops;
                        spot = at;
                        return true;
                    }),
                .leave = Delegate<void(const ui::DragEvent&)>::CreateLambda(
                    [this](const ui::DragEvent&) noexcept { ++leaves; })};
    }

    GraphDropSpot spot{};
    uint32 overs = 0;
    uint32 drops = 0;
    uint32 leaves = 0;
};

ui::DragEvent DragAt(Vec2 at) noexcept {
    return {.pointer = {ui::PointerEventType::Move, at}, .modifiers = {}, .operation = {}};
}

} // namespace

// 빈 곳은 그래프 점만, 핀은 그 핀을 함께 준다. 노드 몸통은 처리기에 묻지 않고 벗어남을 알린다.
TEST(GraphView_CanvasDropSpots) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    DropLog log;
    CHECK(canvas.OnDragOver(DragAt(EmptyPoint)) == ui::DragOverReply::Unhandled);
    canvas.SetDropHandler(log.Handler());
    canvas.SetView(GraphViewTransform{});
    REQUIRE(bench.Paint());

    CHECK(canvas.OnDragOver(DragAt(EmptyPoint)) == ui::DragOverReply::Accept);
    CHECK(log.overs == 1 && !log.spot.pin && log.spot.graph == SampleMain);
    CHECK(log.spot.point == canvas.View().PanelToGraph(EmptyPoint));
    CHECK(canvas.OnDrop(DragAt(EmptyPoint)));
    CHECK(log.drops == 1 && !log.spot.pin);

    // 겹치지 않는 노드 하나를 크게 본다.
    REQUIRE(canvas.JumpToNode(SampleAdd));
    REQUIRE(bench.Paint());
    const GraphPinRef pin{SampleAdd, bench.env.pinResult, PinDirection::Output};
    const Optional<Vec2> end = canvas.PinEndpoint(pin);
    REQUIRE(end);
    const editor::GraphHit hit = canvas.HitTestGraph(*end);
    REQUIRE(hit.kind == editor::GraphHitKind::Pin);
    CHECK(canvas.OnDragOver(DragAt(*end)) == ui::DragOverReply::Accept);
    REQUIRE(log.spot.pin);
    CHECK(log.spot.pin->node == hit.node && log.spot.pin->pin == hit.pin);
    REQUIRE(canvas.HoveredPin());
    CHECK(canvas.HoveredPin()->node == hit.node);

    // 핀이 없는 제목 줄이다.
    Optional<Vec2> body;
    for (float x = 0; !body && x < CanvasViewport.x; x += 4) {
        for (float y = 0; !body && y < CanvasViewport.y; y += 4) {
            if (canvas.HitTestGraph({x, y}).kind == editor::GraphHitKind::Node) {
                body = Vec2{x, y};
            }
        }
    }

    REQUIRE(body);
    const uint32 overs = log.overs;
    CHECK(canvas.OnDragOver(DragAt(*body)) == ui::DragOverReply::Unhandled);
    CHECK(log.overs == overs && log.leaves == 1 && !canvas.HoveredPin());
    CHECK(!canvas.OnDrop(DragAt(*body)));
    CHECK(log.drops == 1);
    canvas.OnDragLeave(DragAt(*body));
    CHECK(log.leaves == 2);

    // 노드를 받는 처리기에는 그 노드를 준다.
    editor::GraphDropHandler takesNodes = log.Handler();
    takesNodes.takesNodes = true;
    canvas.SetDropHandler(Move(takesNodes));
    CHECK(canvas.OnDragOver(DragAt(*body)) == ui::DragOverReply::Accept);
    CHECK(log.spot.node == Optional<Guid>(canvas.HitTestGraph(*body).node) && !log.spot.pin);
    CHECK(canvas.OnDrop(DragAt(*body)) && log.drops == 2);
    CHECK(canvas.OnDragOver(DragAt(*end)) == ui::DragOverReply::Accept);
    CHECK(log.spot.pin && !log.spot.node);
    log.overs = overs;
    log.drops = 1;

    canvas.SetDropHandler({});
    CHECK(canvas.OnDragOver(DragAt(EmptyPoint)) == ui::DragOverReply::Unhandled);
    CHECK(!canvas.OnDrop(DragAt(EmptyPoint)));
    CHECK(log.overs == overs && log.drops == 1);
}

// 읽기 전용 그래프와 모델이 없는 캔버스는 처리기에 묻지 않는다.
TEST(GraphView_CanvasDropReadOnly) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    auto wrapped = SharedPtr<GraphForwardingModel>::TryMake(bench.env.allocator,
                                                            bench.env.allocator, bench.model);
    REQUIRE(wrapped && wrapped.Value()->Listen());
    DropLog log;
    GraphCanvas& canvas = *bench.canvas;
    canvas.SetDropHandler(log.Handler());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(wrapped.Value())));
    REQUIRE(bench.Paint());
    canvas.SetView(GraphViewTransform{});
    CHECK(canvas.OnDrop(DragAt(EmptyPoint)));
    wrapped.Value()->readOnly = true;
    CHECK(canvas.OnDragOver(DragAt(EmptyPoint)) == ui::DragOverReply::Unhandled);
    CHECK(!canvas.OnDrop(DragAt(EmptyPoint)));
    CHECK(log.drops == 1 && log.overs == 0);
    REQUIRE(canvas.SetModel({}));
    CHECK(canvas.OnDragOver(DragAt(EmptyPoint)) == ui::DragOverReply::Unhandled);
}

// 하나는 가운데에, 여럿은 모두 보이게 맞춘다. 다른 그래프면 옮긴 뒤 다음 배치에서 맞춘다.
TEST(GraphView_CanvasShowNodes) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const auto isShown = [&canvas](Guid node) noexcept {
        const auto bounds = canvas.NodeBounds(node);
        if (!bounds) {
            return false;
        }

        const Vec2 low = canvas.View().GraphToPanel(bounds->min);
        const Vec2 high = canvas.View().GraphToPanel(bounds->max);
        return low.x >= 0 && low.y >= 0 && high.x <= CanvasViewport.x && high.y <= CanvasViewport.y;
    };
    const Guid one[] = {SampleAdd};
    CHECK(canvas.ShowNodes(SampleMain, one));
    REQUIRE(bench.Paint());
    CHECK(canvas.IsSelected(SampleAdd) && canvas.Selection().Count() == 1 && isShown(SampleAdd));

    canvas.SetView(GraphViewTransform{});
    const Guid two[] = {SampleParamA, SampleDynamic};
    CHECK(canvas.ShowNodes(SampleMain, two));
    REQUIRE(bench.Paint());
    CHECK(canvas.Selection().Count() == 2 && isShown(SampleParamA) && isShown(SampleDynamic));

    const Guid inner[] = {SampleInner, SampleInnerOutput};
    CHECK(canvas.ShowNodes(SampleCollapsed, inner));
    CHECK(canvas.Graph() == SampleCollapsed);
    REQUIRE(bench.Paint());
    CHECK(canvas.Selection().Count() == 2 && isShown(SampleInner) && isShown(SampleInnerOutput));

    CHECK(!canvas.ShowNodes(SampleCollapsed, {}));
    CHECK(!canvas.ShowNodes(Id(0xBAD), one));
    CHECK(canvas.Graph() == SampleCollapsed);

    // 맞추기 전에 다른 노드로 가면 앞의 맞추기는 하지 않는다.
    CHECK(canvas.ShowNodes(SampleMain, one));
    REQUIRE(bench.Paint());
    CHECK(canvas.ShowNodes(SampleMain, two));
    CHECK(canvas.JumpToNode(SampleAdd));
    REQUIRE(bench.Paint());
    CHECK(canvas.Selection().Count() == 1 && canvas.IsSelected(SampleAdd) && isShown(SampleAdd));
    const auto bounds = canvas.NodeBounds(SampleAdd);
    REQUIRE(bounds);
    const Vec2 center = canvas.View().GraphToPanel((bounds->min + bounds->max) * 0.5f);
    CHECK(math::Abs(center.x - CanvasViewport.x * 0.5f) <= 1.0f &&
          math::Abs(center.y - CanvasViewport.y * 0.5f) <= 1.0f);
}

// 거짓인 종류만 메뉴에서 빠진다. 처리기를 떼면 돌아온다.
TEST(GraphView_CanvasMenuTypeFilter) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const auto count = [&canvas](Name type, usize& all) noexcept {
        usize found = 0;
        all = 0;
        if (!canvas.OpenActionMenu({0, 0}, {})) {
            return found;
        }

        const editor::GraphActionMenu* menu = canvas.OpenedActionMenu();
        for (usize at = 0; menu != nullptr && at < menu->EntryCount(); ++at) {
            ++all;
            found += menu->EntryAt(at).nodeType == type ? 1 : 0;
        }

        canvas.CloseActionMenu();
        return found;
    };
    const Name hidden = bench.env.typeAdd;
    usize all = 0;
    const usize present = count(hidden, all);
    REQUIRE(present != 0);
    canvas.SetMenuTypeFilter(GraphCanvas::MenuTypeFilter::CreateLambda(
        [hidden](Name type) noexcept { return !(type == hidden); }));
    usize filtered = 0;
    CHECK(count(hidden, filtered) == 0 && filtered == all - present);
    canvas.SetMenuTypeFilter({});
    CHECK(count(hidden, filtered) == present && filtered == all);
}

// 호스트 메뉴는 받는 종류만 보이고, 고르면 문서를 고치지 않고 처리기를 부른다. 그 뒤 여는 캔버스
// 메뉴는 그대로다.
TEST(GraphView_CanvasNodeTypeMenu) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const Name wanted = bench.env.typeAdd;
    Name chosen;
    Guid graph{};
    Vec2 point{};
    const auto menu = [&]() noexcept {
        return editor::GraphNodeTypeMenu{
            .accepts = Delegate<bool(Name)>::CreateLambda(
                [wanted](Name type) noexcept { return type == wanted; }),
            .chosen = Delegate<void(Name, Guid, Vec2)>::CreateLambda(
                [&chosen, &graph, &point](Name type, Guid in, Vec2 at) noexcept {
                    chosen = type;
                    graph = in;
                    point = at;
                })};
    };
    CHECK(canvas.OpenNodeTypeMenu({0, 0}, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(!canvas.ActionMenuOpen());

    const auto nodes = [&bench]() noexcept {
        auto read = bench.model->Read();
        return read ? read.Value().View().FindGraph(SampleMain)->nodes.Size() : usize{0};
    };
    const usize before = nodes();
    REQUIRE(canvas.OpenNodeTypeMenu({32, 48}, menu()));
    REQUIRE(canvas.OpenedActionMenu() != nullptr);
    REQUIRE(canvas.OpenedActionMenu()->EntryCount() == 1);
    CHECK(canvas.OpenedActionMenu()->EntryAt(0).nodeType == wanted);
    CHECK(canvas.OpenedActionMenu()->ChooseEntry(0));
    CHECK(!canvas.ActionMenuOpen());
    CHECK(chosen == wanted && graph == SampleMain && point == Vec2(32, 48));
    CHECK(nodes() == before);

    // 캔버스의 거르기도 함께 쓴다.
    canvas.SetMenuTypeFilter(
        GraphCanvas::MenuTypeFilter::CreateLambda([](Name) noexcept { return false; }));
    REQUIRE(canvas.OpenNodeTypeMenu({0, 0}, menu()));
    REQUIRE(canvas.OpenedActionMenu() != nullptr);
    CHECK(canvas.OpenedActionMenu()->EntryCount() == 0);
    canvas.SetMenuTypeFilter({});

    // 고르지 않고 닫은 호스트 메뉴가 다음 메뉴에 남지 않는다.
    chosen = {};
    REQUIRE(canvas.OpenActionMenu({0, 0}, {}));
    REQUIRE(canvas.OpenedActionMenu() != nullptr);
    CHECK(canvas.OpenedActionMenu()->EntryCount() > 1);
    for (usize at = 0; at < canvas.OpenedActionMenu()->EntryCount(); ++at) {
        if (canvas.OpenedActionMenu()->EntryAt(at).nodeType == wanted) {
            CHECK(canvas.OpenedActionMenu()->ChooseEntry(at));
            break;
        }
    }

    CHECK(chosen == Name{} && nodes() == before + 1);
}

} // namespace graph_canvas_drop_tests_file
