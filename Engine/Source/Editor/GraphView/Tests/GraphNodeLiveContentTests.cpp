#include "GraphCanvasTestBench.h"
#include "GraphViewTestLogs.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphNodeLiveContentSource.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>

// 노드의 실행 칸 시험이다(Docs/Design/NodeGraph 11.4.24절 GD-V182).

using namespace rocks;

namespace graph_node_live_content_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeLiveContentSource;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::test::CanvasBench;
using editor::test::GraphViewTestLogs;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr Vec2 SmallLive{40.0f, 20.0f};
constexpr Vec2 WideLive{400.0f, 30.0f};
constexpr StringView LiveWarning =
    "The live content of graph node {Node} could not be made ({Error})";

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

// 누름을 쥐는 실행 칸의 내용이다. handles가 거짓이면 아무것도 처리하지 않는다.
class LiveKnob final : public ui::Element {
    ROCKS_UI_ELEMENT(LiveKnob, Element)

public:
    explicit LiveKnob(Allocator& allocator) noexcept : Element(allocator) {
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override {
        ++events;
        ui::PointerReply reply;
        reply.handled = handles;
        if (event.type == ui::PointerEventType::Move) {
            ++moves;
        }

        reply.capture = handles && event.type == ui::PointerEventType::Down;
        reply.releaseCapture = handles && event.type == ui::PointerEventType::Up;
        return reply;
    }

    uint32 events = 0;
    uint32 moves = 0;
    bool handles = true;
};

// SampleAdd와 SampleToggle만 실행 칸을 갖는다.
class LiveProbe final : public GraphNodeLiveContentSource {
public:
    explicit LiveProbe(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Optional<Vec2> LiveContentSize(const GraphNode& node) const noexcept override {
        ++asked;
        if (!shown) {
            return {};
        }

        return node.id == SampleAdd      ? Optional<Vec2>(addSize)
               : node.id == SampleToggle ? Optional<Vec2>(WideLive)
                                         : Optional<Vec2>();
    }

    Result<SharedPtr<ui::Element>> MakeLiveContent(Guid node) noexcept override {
        ++made;
        if (fails) {
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        auto element = SharedPtr<LiveKnob>::TryMake(allocator_, allocator_);
        if (!element) {
            return Result<SharedPtr<ui::Element>>::Failure(element.Error());
        }

        if (node == SampleAdd) {
            knob = element.Value();
        }

        return Result<SharedPtr<ui::Element>>::Success(element.Value());
    }

    Vec2 addSize = SmallLive;
    bool shown = true;
    bool fails = false;
    mutable uint32 asked = 0;
    uint32 made = 0;
    SharedPtr<LiveKnob> knob;

private:
    Allocator& allocator_;
};

struct LiveBench : CanvasBench {
    bool Begin() noexcept {
        auto made = SharedPtr<LiveProbe>::TryMake(env.allocator, env.allocator);
        if (!Make() || !made || !canvas->JumpToNode(SampleAdd) || !Paint()) {
            return false;
        }

        probe = made.Value();
        addSize = Node(SampleAdd)->Layout().size;
        toggleSize = Node(SampleToggle)->Layout().size;
        return Attach();
    }

    bool Attach() noexcept {
        canvas->SetNodeLiveContentSource(SharedPtr<GraphNodeLiveContentSource>(probe));
        return Paint();
    }

    bool Refresh() noexcept {
        canvas->RefreshNodeLiveContent();
        return Paint();
    }

    const GraphNodeElement* Node(Guid node) const noexcept {
        return canvas->FindNodeElement(node);
    }

    // SampleAdd의 실행 칸 가운데(패널)다.
    Vec2 KnobPoint() const noexcept {
        const GraphNodeElement* add = Node(SampleAdd);
        return canvas->View().GraphToPanel(add->GraphPosition() + add->Layout().live.Center());
    }

    bool Send(ui::PointerEventType type, Vec2 at) noexcept {
        return Pointer(type, at, input::MouseButton::Left) && Paint();
    }

    SharedPtr<LiveProbe> probe;
    Vec2 addSize{};
    Vec2 toggleSize{};
};

} // namespace

// 핀과 본문의 아래, 띠의 위다. 폭은 노드의 폭이고, 넓은 칸은 노드를 넓힌다.
TEST(GraphView_NodeLiveContentLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const GraphPinRowInput row{{20, 10}, {}, PinKind::Data};
    const GraphPinRowInput rows[] = {row};
    GraphNodeLayoutInput input;
    input.titleSize = Vec2{50, 12};
    input.inputs = rows;
    input.outputs = rows;
    input.bodyArrow = true;
    input.bodySize = Vec2{60, 60};
    input.bannerSize = Vec2{30, 12};
    input.advancedArrow = true;
    GraphNodeLayout plain(allocator);
    GraphNodeLayout live(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, plain));
    CHECK(!plain.hasLive);
    input.liveSize = SmallLive;
    REQUIRE(ComputeGraphNodeLayout(style, input, live));
    REQUIRE(live.hasLive && live.hasBody && live.hasBanner && live.hasAdvancedArrow);
    CHECK(Near(live.size.x, plain.size.x) && Near(live.size.y, plain.size.y + SmallLive.y));
    CHECK(Near(live.live.min.x, 0.0f) && Near(live.live.max.x, live.size.x));
    CHECK(live.live.min.y >= live.body.max.y - Tolerance);
    CHECK(live.live.min.y >= live.inputs[0].slot.max.y);
    CHECK(Near(live.live.max.y, live.banner.min.y));
    CHECK(live.advancedArrow.min.y >= live.banner.max.y);

    input.liveSize = WideLive;
    REQUIRE(ComputeGraphNodeLayout(style, input, live));
    CHECK(Near(live.size.x, WideLive.x) && Near(live.live.Size().y, WideLive.y));
    input.liveSize = Vec2{-1.0f, 10.0f};
    CHECK(!ComputeGraphNodeLayout(style, input, live));
}

// 노드마다 크기가 다르다. 없애면 화면 밖의 노드도 처음 크기로 돌아간다. 달라진 노드만 다시 채운다.
TEST(GraphView_NodeLiveContentSizes) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    CHECK(Near(bench.Node(SampleAdd)->Layout().size.y, bench.addSize.y + SmallLive.y));
    CHECK(Near(bench.Node(SampleToggle)->Layout().size.y, bench.toggleSize.y + WideLive.y));
    CHECK(Near(bench.Node(SampleToggle)->Layout().size.x, WideLive.x));
    CHECK(bench.Node(SampleAdd)->LiveContent() != nullptr && bench.probe->made == 2);
    CHECK(bench.Node(SampleSequence)->LiveContent() == nullptr);

    const uint64 added = bench.Node(SampleAdd)->FillRevision();
    const uint64 toggled = bench.Node(SampleToggle)->FillRevision();
    REQUIRE(bench.Refresh());
    CHECK(bench.Node(SampleAdd)->FillRevision() == added);
    bench.probe->addSize.y += 10.0f;
    REQUIRE(bench.Refresh());
    CHECK(bench.Node(SampleAdd)->FillRevision() == added + 1);
    CHECK(bench.Node(SampleToggle)->FillRevision() == toggled && bench.probe->made == 2);

    editor::GraphViewTransform away = bench.canvas->View();
    away.viewOffset = Vec2{100000.0f, 100000.0f};
    bench.canvas->SetView(away);
    bench.probe->shown = false;
    REQUIRE(bench.Refresh());
    CHECK(bench.Node(SampleAdd)->Layout().size == bench.addSize);
    CHECK(bench.Node(SampleToggle)->Layout().size == bench.toggleSize);
    CHECK(bench.Node(SampleAdd)->LiveContent() == nullptr);
    CHECK(!bench.canvas->CanUndoEdit());
}

// 처리기를 떼면 처음 크기다. 다른 처리기를 걸면 그 처리기의 내용이다. 쓸 수 없는 크기는 없는
// 것이다.
TEST(GraphView_NodeLiveContentDetaches) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    const ui::Element* first = bench.Node(SampleAdd)->LiveContent();
    auto other = SharedPtr<LiveProbe>::TryMake(bench.env.allocator, bench.env.allocator);
    REQUIRE(other);
    bench.canvas->SetNodeLiveContentSource(SharedPtr<GraphNodeLiveContentSource>(other.Value()));
    REQUIRE(bench.Paint());
    CHECK(other.Value()->made == 2);
    CHECK(bench.Node(SampleAdd)->LiveContent() == other.Value()->knob.Get());
    CHECK(bench.Node(SampleAdd)->LiveContent() != first);

    other.Value()->addSize = Vec2{10.0f, 0.0f};
    bench.canvas->RefreshNodeLiveContent();
    REQUIRE(bench.Paint());
    CHECK(!bench.Node(SampleAdd)->Layout().hasLive);
    bench.canvas->SetNodeLiveContentSource({});
    REQUIRE(bench.Paint());
    CHECK(bench.Node(SampleAdd)->Layout().size == bench.addSize);
    CHECK(bench.Node(SampleToggle)->Layout().size == bench.toggleSize);
}

// 내용이 누름을 쥐면 노드는 움직이지 않는다. 끄는 동안 노드를 다시 채워도 같은 내용이라 이어진다.
TEST(GraphView_NodeLiveContentDrags) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = *bench.canvas;
    canvas.ClearSelection();
    const Vec2 place = bench.Node(SampleAdd)->GraphPosition();
    const Vec2 at = bench.KnobPoint();
    REQUIRE(bench.Send(ui::PointerEventType::Move, at));
    REQUIRE(bench.Send(ui::PointerEventType::Down, at));
    CHECK(canvas.Selection().Count() == 0);
    REQUIRE(bench.Send(ui::PointerEventType::Move, at + Vec2{30.0f, 0.0f}));
    const uint32 moves = bench.probe->knob->moves;
    CHECK(moves > 0);

    Array<GraphDiagnostic> diagnostics(bench.env.allocator);
    GraphDiagnostic diagnostic(bench.env.allocator);
    diagnostic.node = SampleAdd;
    diagnostic.severity = GraphDiagnosticSeverity::Error;
    REQUIRE(diagnostic.message.TryAssign("Broken") && diagnostics.TryPushBack(Move(diagnostic)));
    REQUIRE(canvas.SetDiagnostics(diagnostics.View()) && bench.Paint());
    CHECK(bench.Node(SampleAdd)->LiveContent() == bench.probe->knob.Get());
    REQUIRE(bench.Send(ui::PointerEventType::Move, at + Vec2{60.0f, 0.0f}));
    CHECK(bench.probe->knob->moves > moves);
    REQUIRE(bench.Send(ui::PointerEventType::Up, at + Vec2{60.0f, 0.0f}));
    CHECK(bench.Node(SampleAdd)->GraphPosition() == place && !canvas.CanUndoEdit());
}

// 읽기 전용 캔버스에서도 내용은 누름을 받는다. 문서를 바꾸지 않는다.
TEST(GraphView_NodeLiveContentReadOnly) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    bench.canvas->SetReadOnly(true);
    REQUIRE(bench.Paint() && bench.canvas->IsReadOnly());
    const Vec2 at = bench.KnobPoint();
    REQUIRE(bench.Send(ui::PointerEventType::Down, at));
    const uint32 moves = bench.probe->knob->moves;
    REQUIRE(bench.Send(ui::PointerEventType::Move, at + Vec2{200.0f, 200.0f}));
    CHECK(bench.probe->knob->moves > moves);
    REQUIRE(bench.Send(ui::PointerEventType::Up, at + Vec2{200.0f, 200.0f}));
}

// 끄는 동안 노드를 지우면 끌기도 끝난다. 되살린 노드의 내용은 새로 만든다.
TEST(GraphView_NodeLiveContentDeletedWhileDragging) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    GraphCanvas& canvas = *bench.canvas;
    const Vec2 at = bench.KnobPoint();
    REQUIRE(bench.Send(ui::PointerEventType::Down, at));
    const SharedPtr<LiveKnob> old = bench.probe->knob;
    const Guid only[] = {SampleAdd};
    canvas.SetSelection(only);
    REQUIRE(canvas.DeleteSelection().IsSuccess() && bench.Paint());
    REQUIRE(bench.Node(SampleAdd) == nullptr);
    const uint32 events = old->events;
    REQUIRE(bench.Send(ui::PointerEventType::Move, at + Vec2{30.0f, 0.0f}));
    REQUIRE(bench.Send(ui::PointerEventType::Up, at + Vec2{30.0f, 0.0f}));
    CHECK(old->events == events);
    REQUIRE(canvas.UndoEdit() && bench.Paint());
    REQUIRE(bench.Node(SampleAdd) != nullptr);
    CHECK(bench.Node(SampleAdd)->LiveContent() == bench.probe->knob.Get());
    CHECK(bench.probe->knob.Get() != old.Get());
}

// 내용이 처리하지 않은 누름은 노드로 간다. 노드가 골라지고 끌린다.
TEST(GraphView_NodeLiveContentPassesPress) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    bench.probe->knob->handles = false;
    bench.canvas->ClearSelection();
    const Vec2 place = bench.Node(SampleAdd)->GraphPosition();
    const Vec2 at = bench.KnobPoint();
    REQUIRE(bench.Send(ui::PointerEventType::Down, at));
    REQUIRE(bench.Send(ui::PointerEventType::Move, at + Vec2{64.0f, 0.0f}));
    REQUIRE(bench.Send(ui::PointerEventType::Up, at + Vec2{64.0f, 0.0f}));
    CHECK(bench.probe->knob->events > 0);
    CHECK(bench.canvas->Selection().Contains(SampleAdd));
    CHECK(bench.Node(SampleAdd)->GraphPosition().x > place.x);
}

// 상세 등급이 낮으면 숨기고 자리는 남긴다.
TEST(GraphView_NodeLiveContentDetail) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    const ui::Element* content = bench.Node(SampleAdd)->LiveContent();
    CHECK(content->GetVisibility() == ui::Visibility::Visible);
    const Vec2 size = bench.Node(SampleAdd)->Layout().size;
    editor::GraphViewTransform small = bench.canvas->View();
    small.zoomLevel = 0;
    small.SetCenter(bench.Node(SampleAdd)->GraphPosition(), editor::test::CanvasViewport);
    bench.canvas->SetView(small);
    REQUIRE(bench.Paint());
    CHECK(content->GetVisibility() == ui::Visibility::Hidden);
    CHECK(bench.Node(SampleAdd)->Layout().size == size);
}

// 만들지 못하면 자리를 비워 두고 알린다.
TEST(GraphView_NodeLiveContentFailure) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    auto failing = SharedPtr<LiveProbe>::TryMake(bench.env.allocator, bench.env.allocator);
    REQUIRE(failing);
    failing.Value()->fails = true;
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    bench.canvas->SetNodeLiveContentSource(SharedPtr<GraphNodeLiveContentSource>(failing.Value()));
    REQUIRE(bench.Paint());
    CHECK(bench.Node(SampleAdd)->LiveContent() == nullptr);
    CHECK(bench.Node(SampleAdd)->Layout().hasLive);
    CHECK(logs.Count(LogLevel::Warning, LiveWarning) == 2);
}

// 같은 그래프를 두 캔버스에서 본다. 처리기를 건 쪽만 바뀐다.
TEST(GraphView_NodeLiveContentPerCanvas) {
    LiveBench bench;
    REQUIRE(bench.Begin());
    auto second = SharedPtr<GraphCanvas>::TryMake(bench.env.allocator, bench.env.allocator,
                                                  SharedPtr<ui::TextShaper>(bench.shaper));
    REQUIRE(second && second.Value()->SetModel(bench.model));
    REQUIRE(bench.root->TryAddChild(second.Value()));
    REQUIRE(bench.Paint());
    const GraphNodeElement* other = second.Value()->FindNodeElement(SampleAdd);
    REQUIRE(other != nullptr);
    CHECK(other->Layout().size == bench.addSize && other->LiveContent() == nullptr);
    CHECK(Near(bench.Node(SampleAdd)->Layout().size.y, bench.addSize.y + SmallLive.y));
}

} // namespace graph_node_live_content_tests_file
