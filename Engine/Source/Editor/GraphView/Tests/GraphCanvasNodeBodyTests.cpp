#include "../Private/GraphGalleryPage.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestShaper.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeBodySide.h>
#include <GraphView/GraphNodeBodySource.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeLayout.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>

// 노드 본문 시험이다(Docs/Design/NodeGraph 11.4.17절): 자리 고르기와 배치식, 제목 화살표
// 클릭(SetLayout 하나, undo, 읽기 전용), 본문 Element의 수명(다시 채우면 그대로, 접으면 떼고,
// 다시 만들면 새로 받음), 처리기가 없거나 본문이 없는 노드.

using namespace rocks;

namespace graph_canvas_node_body_tests_file {

using editor::ChooseGraphNodeBodySide;
using editor::GraphAdvancedArrowState;
using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphHitKind;
using editor::GraphNodeBodySide;
using editor::GraphNodeBodySource;
using editor::GraphNodeButton;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestShaper;

namespace {

constexpr Vec2 NodeBodyViewport{1000, 700};
constexpr float NodeBodyTolerance = 1e-3f;
constexpr Vec2 NodeBodySize{106, 106};

bool NodeBodyNear(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) <= NodeBodyTolerance && math::Abs(a.y - b.y) <= NodeBodyTolerance;
}

// 정한 노드 하나만 본문을 갖는다. 만든 횟수를 센다.
class NodeBodyProbe final : public GraphNodeBodySource {
public:
    explicit NodeBodyProbe(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    bool HasBody(const nodegraph::GraphNode& node) const noexcept override {
        return node.id == owner;
    }

    Vec2 BodySize() const noexcept override {
        return NodeBodySize;
    }

    Result<SharedPtr<ui::Element>> MakeBody(Guid node) noexcept override {
        ++made;
        lastNode = node;
        if (fails) {
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        auto body = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
        return body ? Result<SharedPtr<ui::Element>>::Success(body.Value())
                    : Result<SharedPtr<ui::Element>>::Failure(body.Error());
    }

    Guid owner;
    Guid lastNode;
    uint32 made = 0;
    bool fails = false;

private:
    Allocator& allocator_;
};

// 갤러리 쪽을 창 하나에 띄우고 고급 핀이 없는 노드에 본문을 준다.
struct NodeBodyBench {
    bool Make() noexcept {
        auto madePage = SharedPtr<GraphGalleryPage>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
        if (!shaper || !madePage || !madePage.Value()->Initialize(nullptr)) {
            return false;
        }

        page = madePage.Value();
        auto madeOverlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!madeOverlay || !madeOverlay.Value()->TryAddChild(page)) {
            return false;
        }

        overlay = madeOverlay.Value();
        app.SetRoot(overlay);
        auto madeModel =
            SharedPtr<GraphForwardingModel>::TryMake(allocator, allocator, page->Sample().Model());
        auto madeProbe = SharedPtr<NodeBodyProbe>::TryMake(allocator, allocator);
        if (!Frame() || !madeModel || !madeModel.Value()->Listen() || !madeProbe) {
            return false;
        }

        model = madeModel.Value();
        probe = madeProbe.Value();
        if (!Canvas().SetModel(SharedPtr<editor::GraphViewModel>(model)) || !Frame()) {
            return false;
        }

        for (usize index = 0; index < Canvas().NodeElementCount(); ++index) {
            const GraphNodeElement* node = Canvas().NodeElementAt(index);
            if (node != nullptr && !node->Content().advancedArrow && !node->Content().reroute) {
                probe->owner = node->Content().node;
            }
        }

        Canvas().SetNodeBodySource(SharedPtr<GraphNodeBodySource>(probe));
        return !(probe->owner == Guid{}) && Frame();
    }

    GraphCanvas& Canvas() noexcept {
        return *page->Canvas();
    }

    const GraphNodeElement& Node() noexcept {
        return *Canvas().FindNodeElement(probe->owner);
    }

    bool Frame() noexcept {
        return static_cast<bool>(app.SynthesizePointerMoves()) &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(NodeBodyViewport, {}), 1));
    }

    // 노드 로컬 점의 창 좌표다.
    Vec2 Window(Vec2 nodeLocal) noexcept {
        const Vec2 graph = Node().GraphPosition() + nodeLocal;
        return Canvas().GetGeometry().render.Apply(Canvas().View().GraphToPanel(graph));
    }

    Vec2 ArrowPoint() noexcept {
        return Window(Node().Layout().bodyArrow.Center());
    }

    bool Pointer(ui::PointerEventType type, Vec2 at) noexcept {
        ui::PointerEvent event{type, at};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app.RoutePointer(event)) && Frame();
    }

    bool Click(Vec2 at) noexcept {
        return Pointer(ui::PointerEventType::Down, at) && Pointer(ui::PointerEventType::Up, at);
    }

    SystemAllocator allocator;
    Result<SharedPtr<GraphViewTestShaper>> shaper =
        SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    SharedPtr<GraphGalleryPage> page;
    SharedPtr<ui::Overlay> overlay;
    ui::Application app{allocator};
    SharedPtr<GraphForwardingModel> model;
    SharedPtr<NodeBodyProbe> probe;
};

} // namespace

// 줄이 적은 쪽 아래에 놓는다. 출력이 없으면 왼쪽, 같으면 두 열 아래다.
TEST(GraphView_NodeBodySide) {
    CHECK(ChooseGraphNodeBodySide(0, 1) == GraphNodeBodySide::Left);
    CHECK(ChooseGraphNodeBodySide(2, 0) == GraphNodeBodySide::Left);
    CHECK(ChooseGraphNodeBodySide(0, 0) == GraphNodeBodySide::Left);
    CHECK(ChooseGraphNodeBodySide(2, 1) == GraphNodeBodySide::Right);
    CHECK(ChooseGraphNodeBodySide(1, 1) == GraphNodeBodySide::Below);
}

// 본문은 고른 열 아래에 놓이고 노드가 그만큼 커진다. 접힌 노드에는 화살표만 있다.
TEST(GraphView_NodeBodyLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const GraphPinRowInput row{{20, 10}, {}, nodegraph::PinKind::Data};
    const GraphPinRowInput rows[] = {row, row, row};
    const auto layoutOf = [&](usize inputs, usize outputs, bool shown,
                              GraphNodeLayout& out) noexcept {
        GraphNodeLayoutInput input;
        input.titleSize = Vec2{50, 12};
        input.inputs = Span<const GraphPinRowInput>(rows, inputs);
        input.outputs = Span<const GraphPinRowInput>(rows, outputs);
        input.bodyArrow = true;
        input.bodySize = shown ? NodeBodySize : Vec2{};
        return static_cast<bool>(ComputeGraphNodeLayout(style, input, out));
    };

    struct Case {
        usize inputs;
        usize outputs;
    };
    for (const Case& item : {Case{1, 2}, Case{2, 1}, Case{1, 1}, Case{0, 1}, Case{3, 0}}) {
        GraphNodeLayout folded(allocator);
        GraphNodeLayout open(allocator);
        REQUIRE(layoutOf(item.inputs, item.outputs, false, folded));
        REQUIRE(layoutOf(item.inputs, item.outputs, true, open));
        CHECK(folded.hasBodyArrow && !folded.hasBody);
        REQUIRE(open.hasBodyArrow && open.hasBody);
        CHECK(NodeBodyNear(open.body.Size(), NodeBodySize));
        CHECK(open.size.y > folded.size.y);
        // 화살표는 제목 오른쪽 끝 안에 있고 제목 글자와 겹치지 않는다.
        CHECK(open.bodyArrow.max.x <= open.size.x && open.bodyArrow.min.x >= open.titleText.max.x);
        CHECK(open.bodyArrow.min.y >= open.title.min.y && open.bodyArrow.max.y <= open.title.max.y);
        // 본문은 노드 안에 있고 어느 핀 줄과도 겹치지 않는다.
        CHECK(open.body.min.x >= 0.0f && open.body.max.x <= open.size.x + NodeBodyTolerance);
        CHECK(open.body.max.y <= open.size.y + NodeBodyTolerance);
        const auto clear = [&](const Box2<float>& slot) noexcept {
            return slot.max.x <= open.body.min.x + NodeBodyTolerance ||
                   slot.min.x >= open.body.max.x - NodeBodyTolerance ||
                   slot.max.y <= open.body.min.y + NodeBodyTolerance;
        };
        for (const auto& pin : open.inputs) {
            CHECK(clear(pin.slot));
        }

        for (const auto& pin : open.outputs) {
            CHECK(clear(pin.slot));
        }

        switch (ChooseGraphNodeBodySide(item.inputs, item.outputs)) {
        case GraphNodeBodySide::Left:
            CHECK(math::Abs(open.body.min.x) <= NodeBodyTolerance);
            break;
        case GraphNodeBodySide::Right:
            CHECK(math::Abs(open.body.max.x - open.size.x) <= NodeBodyTolerance);
            break;
        case GraphNodeBodySide::Below:
            CHECK(math::Abs(open.body.Center().x - open.size.x * 0.5f) <= NodeBodyTolerance);
            break;
        }
    }
}

// 제목 화살표를 누르면 본문이 열리고 닫힌다. 바꾸기마다 undo 하나다. 처리기가 없거나 본문이 없는
// 노드에는 화살표가 없다.
TEST(GraphView_CanvasNodeBodyToggle) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Node().Layout().hasBodyArrow);
    CHECK(!bench.Node().Content().bodyShown && bench.Node().Body() == nullptr);
    CHECK(bench.probe->made == 0);
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const GraphNodeElement* node = canvas.NodeElementAt(index);
        CHECK(node->Content().bodyArrow == (node->Content().node == bench.probe->owner));
    }

    const Vec2 folded = bench.Node().Layout().size;
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Node().ButtonState(GraphNodeButton::Body) == GraphAdvancedArrowState::Hovered);
    const usize selected = canvas.Selection().Count();
    REQUIRE(bench.Click(bench.ArrowPoint()));
    CHECK(bench.Node().Content().bodyShown && bench.Node().Body() != nullptr);
    CHECK(bench.probe->made == 1 && bench.probe->lastNode == bench.probe->owner);
    CHECK(bench.Node().Layout().size.y > folded.y);
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Show Node Preview");
    CHECK(canvas.Selection().Count() == selected);
    CHECK(!canvas.SetNodeBodyShown(bench.probe->owner, true));

    REQUIRE(canvas.UndoEdit());
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Content().bodyShown && bench.Node().Body() == nullptr);

    REQUIRE(canvas.SetNodeBodyShown(bench.probe->owner, true));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(bench.ArrowPoint()));
    CHECK(!bench.Node().Content().bodyShown);
    CHECK(bench.model->lastTitle.View() == "Hide Node Preview");

    canvas.SetNodeBodySource({});
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Content().bodyArrow && !bench.Node().Layout().hasBodyArrow);
    CHECK(!canvas.SetNodeBodyShown(bench.probe->owner, true));
}

// 실시간 표시를 켜면 접힌 본문도 펼치고 undo 하나로 함께 되돌린다. 끄면 펼친 채다.
TEST(GraphView_CanvasNodeBodyLive) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    CHECK(!bench.Node().Content().bodyLive);
    CHECK(!canvas.SetNodeBodyLive(bench.probe->owner, false));
    REQUIRE(canvas.SetNodeBodyLive(bench.probe->owner, true));
    REQUIRE(bench.Frame());
    CHECK(bench.Node().Content().bodyLive && bench.Node().Content().bodyShown);
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Enable Realtime Preview");
    REQUIRE(canvas.UndoEdit());
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Content().bodyLive && !bench.Node().Content().bodyShown);

    REQUIRE(canvas.SetNodeBodyLive(bench.probe->owner, true));
    REQUIRE(canvas.SetNodeBodyLive(bench.probe->owner, false));
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Content().bodyLive && bench.Node().Content().bodyShown);
    CHECK(bench.model->lastTitle.View() == "Disable Realtime Preview");

    // 본문이 없는 노드는 바꾸지 않는다.
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const Guid node = canvas.NodeElementAt(index)->Content().node;
        CHECK(node == bench.probe->owner || !canvas.SetNodeBodyLive(node, true));
    }
}

// 읽기 전용이면 화살표를 눌러도 바뀌지 않고, 줄 밖에서 놓아도 바뀌지 않는다.
TEST(GraphView_CanvasNodeBodyCancel) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    const Vec2 arrow = bench.ArrowPoint();
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, arrow));
    CHECK(bench.Node().ButtonState(GraphNodeButton::Body) == GraphAdvancedArrowState::Pressed);
    const Vec2 title = bench.Window(bench.Node().Layout().titleText.Center());
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, title));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, title));
    CHECK(bench.model->executes == 0 && !bench.Node().Content().bodyShown);

    bench.model->readOnly = true;
    REQUIRE(bench.Click(arrow));
    CHECK(bench.model->executes == 0 && !bench.Node().Content().bodyShown);
}

// 눈 단추는 처리기가 있을 때만 화살표 왼쪽에 있다. 누르면 그 노드로 처리기를 부르고 문서와 선택은
// 그대로다. 읽기 전용이어도 된다.
TEST(GraphView_CanvasNodePreviewButton) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    CHECK(!bench.Node().Layout().hasPreviewButton);
    const float narrow = bench.Node().Layout().titleText.Size().x;
    uint32 presses = 0;
    Guid pressed;
    canvas.SetOnPreviewNode(
        GraphCanvas::PreviewNodeHandler::CreateLambda([&presses, &pressed](Guid node) noexcept {
            ++presses;
            pressed = node;
        }));
    REQUIRE(bench.Frame());
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const GraphNodeElement* node = canvas.NodeElementAt(index);
        CHECK(node->Content().previewButton == (node->Content().node == bench.probe->owner));
    }

    const GraphNodeLayout& layout = bench.Node().Layout();
    REQUIRE(layout.hasPreviewButton && layout.hasBodyArrow);
    CHECK(layout.previewButton.max.x <= layout.bodyArrow.min.x + NodeBodyTolerance);
    CHECK(layout.previewButton.min.x >= layout.titleText.max.x);
    CHECK(math::Abs(layout.titleText.Size().x - narrow) <= NodeBodyTolerance);

    const Vec2 eye = bench.Window(layout.previewButton.Center());
    const usize selected = canvas.Selection().Count();
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, eye));
    CHECK(bench.Node().ButtonState(GraphNodeButton::Preview) == GraphAdvancedArrowState::Hovered);
    CHECK(bench.Node().ButtonState(GraphNodeButton::Body) == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Click(eye));
    CHECK(presses == 1 && pressed == bench.probe->owner);
    CHECK(bench.model->executes == 0 && canvas.Selection().Count() == selected);

    // 밖에서 놓으면 부르지 않는다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, eye));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Node().ButtonState(GraphNodeButton::Preview) == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint()));
    CHECK(presses == 1 && !bench.Node().Content().bodyShown);

    bench.model->readOnly = true;
    REQUIRE(bench.Click(eye));
    CHECK(presses == 2);

    canvas.SetOnPreviewNode({});
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Layout().hasPreviewButton);
}

// 보고 있는 노드의 제목만 강조색이다. 노드를 다시 만들어도 남고, 크기와 핀 자리는 그대로다.
TEST(GraphView_CanvasPreviewedNode) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    const Vec2 size = bench.Node().Layout().size;
    const auto countPreviewed = [&]() noexcept {
        usize count = 0;
        for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
            count += canvas.NodeElementAt(index)->IsPreviewed() ? 1 : 0;
        }

        return count;
    };
    CHECK(countPreviewed() == 0);
    canvas.SetPreviewedNode(bench.probe->owner);
    CHECK(canvas.PreviewedNode() == bench.probe->owner);
    CHECK(countPreviewed() == 1 && bench.Node().IsPreviewed());
    REQUIRE(bench.Frame());
    CHECK(NodeBodyNear(bench.Node().Layout().size, size));

    canvas.SetNodeStyle(canvas.NodeStyle());
    REQUIRE(bench.Frame());
    CHECK(countPreviewed() == 1 && bench.Node().IsPreviewed());

    canvas.SetPreviewedNode(Guid{0x77, 1});
    CHECK(countPreviewed() == 0);
    canvas.SetPreviewedNode(bench.probe->owner);
    canvas.SetPreviewedNode(Guid{});
    CHECK(countPreviewed() == 0);
}

// 노드를 다시 채워도 본문 Element는 그대로다. 노드 Element를 다시 만들면 처리기에 다시 묻는다.
// 만들지 못하면 자리는 비어 있다.
TEST(GraphView_CanvasNodeBodyLifetime) {
    NodeBodyBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(canvas.SetNodeBodyShown(bench.probe->owner, true));
    REQUIRE(bench.Frame());
    const ui::Element* body = bench.Node().Body();
    REQUIRE(body != nullptr);
    CHECK(NodeBodyNear(body->GetGeometry().size, NodeBodySize));

    // 진단이 바뀌면 그 노드를 다시 채운다.
    nodegraph::GraphDiagnostic wrong(bench.allocator);
    wrong.node = bench.probe->owner;
    wrong.severity = nodegraph::GraphDiagnosticSeverity::Error;
    REQUIRE(wrong.message.TryAssign("Wrong"));
    REQUIRE(canvas.SetDiagnostics(Span<const nodegraph::GraphDiagnostic>(&wrong, 1)));
    REQUIRE(bench.Frame());
    CHECK(bench.Node().Content().marked);
    CHECK(bench.Node().Body() == body && bench.probe->made == 1);

    canvas.SetNodeStyle(canvas.NodeStyle());
    REQUIRE(bench.Frame());
    CHECK(bench.Node().Body() != nullptr && bench.probe->made == 2);

    bench.probe->fails = true;
    canvas.SetNodeStyle(canvas.NodeStyle());
    REQUIRE(bench.Frame());
    CHECK(bench.Node().Body() == nullptr && bench.Node().Layout().hasBody);
}

} // namespace graph_canvas_node_body_tests_file
