#include "../Private/GraphGalleryPage.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeControls.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeLayout.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuPanel.h>

// 편집기가 노드에 두는 단추 시험이다(Docs/Design/NodeGraph 11.4.18절): 배치식, 바로 하는 단추,
// 메뉴를 여는 단추, 읽기 전용, 처리기 떼기.

using namespace rocks;

namespace graph_canvas_node_controls_tests_file {

using editor::GraphAdvancedArrowState;
using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphNodeButton;
using editor::GraphNodeControl;
using editor::GraphNodeControls;
using editor::GraphNodeControlSet;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestShaper;

namespace {

constexpr Vec2 NodeControlsViewport{1000, 700};
constexpr float NodeControlsTolerance = 1e-3f;

bool Inside(const Box2<float>& inner, const Box2<float>& outer) noexcept {
    return inner.min.x >= outer.min.x - NodeControlsTolerance &&
           inner.min.y >= outer.min.y - NodeControlsTolerance &&
           inner.max.x <= outer.max.x + NodeControlsTolerance &&
           inner.max.y <= outer.max.y + NodeControlsTolerance;
}

// 정한 노드 하나에 단추 셋을 둔다: Add Input은 바로 하고 나머지는 메뉴다.
class NodeControlsProbe final : public GraphNodeControls {
public:
    GraphNodeControlSet ControlsOf(const nodegraph::GraphReadView&,
                                   const nodegraph::GraphNode& node) const noexcept override {
        return node.id == owner ? GraphNodeControlSet{.addInput = GraphNodeControl::Press,
                                                      .addOutput = GraphNodeControl::Menu,
                                                      .title = GraphNodeControl::Menu}
                                : GraphNodeControlSet{};
    }

    void Press(Guid node, GraphNodeButton button) noexcept override {
        ++presses;
        lastNode = node;
        lastButton = button;
    }

    Result<void> FillMenu(Guid node, GraphNodeButton button,
                          ui::MenuBuilder& menu) noexcept override {
        ++fills;
        lastNode = node;
        lastButton = button;
        if (hasEntries) {
            menu.AddEntry(Text(Invariant("First")), {});
            menu.AddEntry(Text(Invariant("Second")), {});
        }

        return Result<void>::Success();
    }

    Guid owner;
    Guid lastNode;
    GraphNodeButton lastButton = GraphNodeButton::Preview;
    uint32 presses = 0;
    uint32 fills = 0;
    bool hasEntries = true;
};

struct NodeControlsBench {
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
        auto madeProbe = SharedPtr<NodeControlsProbe>::TryMake(allocator);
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

        Canvas().SetNodeControls(SharedPtr<GraphNodeControls>(probe));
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
               static_cast<bool>(
                   app.UpdatePaintCache(ui::Geometry::Root(NodeControlsViewport, {}), 1));
    }

    bool Pointer(ui::PointerEventType type, const Box2<float>& box) noexcept {
        const Vec2 graph = Node().GraphPosition() + box.Center();
        ui::PointerEvent event{
            type, Canvas().GetGeometry().render.Apply(Canvas().View().GraphToPanel(graph))};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(app.RoutePointer(event)) && Frame();
    }

    bool Click(const Box2<float>& box) noexcept {
        return Pointer(ui::PointerEventType::Down, box) && Pointer(ui::PointerEventType::Up, box);
    }

    SystemAllocator allocator;
    Result<SharedPtr<GraphViewTestShaper>> shaper =
        SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    SharedPtr<GraphGalleryPage> page;
    SharedPtr<ui::Overlay> overlay;
    ui::Application app{allocator};
    SharedPtr<GraphForwardingModel> model;
    SharedPtr<NodeControlsProbe> probe;
};

} // namespace

// 핀을 더하는 단추는 그 열의 핀 줄과 본문 사이 한 줄이고, 메뉴 단추는 눈과 화살표의 왼쪽이다.
TEST(GraphView_NodeControlsLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const GraphPinRowInput row{{20, 10}, {}, nodegraph::PinKind::Data};
    const GraphPinRowInput rows[] = {row, row};
    GraphNodeLayoutInput input;
    input.titleSize = Vec2{50, 12};
    input.inputs = Span<const GraphPinRowInput>(rows, 2);
    input.outputs = Span<const GraphPinRowInput>(rows, 1);
    GraphNodeLayout plain(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, plain));
    CHECK(!plain.hasMenuButton && !plain.addInput.isShown && !plain.addOutput.isShown);

    input.bodyArrow = true;
    input.previewButton = true;
    input.menuButton = true;
    input.addInputSize = Vec2{60, 14};
    input.addOutputSize = Vec2{70, 14};
    input.bodySize = Vec2{106, 106};
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    REQUIRE(layout.hasMenuButton && layout.addInput.isShown && layout.addOutput.isShown);
    const Box2<float> whole({0, 0}, layout.size);
    CHECK(Inside(layout.menuButton, layout.title));
    CHECK(layout.menuButton.max.x <= layout.previewButton.min.x + NodeControlsTolerance);
    CHECK(layout.menuButton.min.x >= layout.titleText.max.x);

    const editor::GraphAddPinLayout* const buttons[] = {&layout.addInput, &layout.addOutput};
    for (const editor::GraphAddPinLayout* button : buttons) {
        CHECK(Inside(button->box, whole));
        CHECK(Inside(button->icon, button->box) && Inside(button->label, button->box));
    }

    // 그림은 핀 그림과 세로로 맞고, 두 단추는 서로와 핀 줄과 본문에 겹치지 않는다.
    CHECK(math::Abs(layout.addInput.icon.min.x - layout.inputs[0].icon.min.x) <=
          NodeControlsTolerance);
    CHECK(math::Abs(layout.addOutput.icon.max.x - layout.outputs[0].icon.max.x) <=
          NodeControlsTolerance);
    CHECK(layout.addInput.box.min.y >= layout.inputs[1].slot.max.y - NodeControlsTolerance);
    CHECK(layout.addOutput.box.min.y >= layout.outputs[0].slot.max.y - NodeControlsTolerance);
    CHECK(layout.addInput.box.max.x <= layout.addOutput.box.min.x + NodeControlsTolerance);
    REQUIRE(layout.hasBody);
    CHECK(layout.body.min.y >= layout.addOutput.box.max.y - NodeControlsTolerance);

    // 핀이 없는 쪽에도 놓인다.
    input.inputs = {};
    input.bodySize = {};
    GraphNodeLayout empty(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, empty));
    CHECK(empty.addInput.isShown && empty.columnSplit > 0.0f);
    CHECK(empty.addInput.box.max.x <= empty.columnSplit + NodeControlsTolerance);

    input.addInputSize = Vec2{-1, 10};
    CHECK(ComputeGraphNodeLayout(style, input, empty).Error() == ErrorCode::InvalidArgument);
}

// 바로 하는 단추는 놓을 때 한 번 부른다. 선택은 그대로다.
TEST(GraphView_NodeControlsPress) {
    NodeControlsBench bench;
    REQUIRE(bench.Make());
    const Box2<float> button = bench.Node().Layout().addInput.box;
    REQUIRE(bench.Node().Layout().addInput.isShown);
    for (usize index = 0; index < bench.Canvas().NodeElementCount(); ++index) {
        const GraphNodeElement* node = bench.Canvas().NodeElementAt(index);
        CHECK(node->Layout().addInput.isShown == (node->Content().node == bench.probe->owner));
    }

    const usize selected = bench.Canvas().Selection().Count();
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, button));
    CHECK(bench.Node().ButtonState(GraphNodeButton::AddInput) == GraphAdvancedArrowState::Hovered);
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, button));
    CHECK(bench.probe->presses == 0u);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, button));
    CHECK(bench.probe->presses == 1u && bench.probe->lastNode == bench.probe->owner);
    CHECK(bench.probe->lastButton == GraphNodeButton::AddInput);
    CHECK(!bench.Canvas().ContextMenuOpen() && bench.probe->fills == 0u);
    CHECK(bench.Canvas().Selection().Count() == selected);

    // 밖에서 놓으면 부르지 않는다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, button));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.Node().Layout().titleText));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.Node().Layout().titleText));
    CHECK(bench.probe->presses == 1u);
}

TEST(GraphView_NodeControlsMenu) {
    NodeControlsBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Click(bench.Node().Layout().menuButton));
    REQUIRE(canvas.OpenedContextMenu() != nullptr);
    CHECK(canvas.OpenedContextMenu()->ChildCount() == 2u);
    CHECK(bench.probe->lastButton == GraphNodeButton::Menu && bench.probe->presses == 0u);
    canvas.CloseContextMenu();
    REQUIRE(bench.Frame());

    REQUIRE(bench.Click(bench.Node().Layout().addOutput.box));
    CHECK(canvas.ContextMenuOpen() && bench.probe->lastButton == GraphNodeButton::AddOutput);
    CHECK(bench.probe->fills == 2u);

    // 처리기를 떼면 메뉴도 단추도 없다.
    canvas.SetNodeControls({});
    CHECK(!canvas.ContextMenuOpen());
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Layout().hasMenuButton && !bench.Node().Layout().addOutput.isShown);

    // 노드 메뉴는 단추의 메뉴와 섞이지 않는다.
    canvas.SetNodeControls(SharedPtr<GraphNodeControls>(bench.probe));
    REQUIRE(bench.Frame());
    REQUIRE(canvas.OpenNodeContextMenu(bench.probe->owner, bench.Node().GraphPosition()));
    CHECK(bench.probe->fills == 2u);
    canvas.CloseContextMenu();
    REQUIRE(bench.Frame());

    // 채울 것이 없으면 열지 않는다.
    bench.probe->hasEntries = false;
    REQUIRE(bench.Click(bench.Node().Layout().menuButton));
    CHECK(bench.probe->fills == 3u && !canvas.ContextMenuOpen());
}

TEST(GraphView_NodeControlsReadOnly) {
    NodeControlsBench bench;
    REQUIRE(bench.Make());
    const Box2<float> button = bench.Node().Layout().addInput.box;
    bench.model->readOnly = true;
    // 아직 다시 그리지 않은 단추를 눌러도 부르지 않는다.
    REQUIRE(bench.Click(button));
    CHECK(bench.probe->presses == 0u);
    bench.Canvas().SetNodeControls(SharedPtr<GraphNodeControls>(bench.probe));
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().Layout().addInput.isShown && !bench.Node().Layout().hasMenuButton);
}

} // namespace graph_canvas_node_controls_tests_file
