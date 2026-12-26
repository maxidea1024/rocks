#include "../Private/GraphGalleryPage.h"
#include "../Private/GraphPinValueEditor.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeInnerPins.h>
#include <GraphView/GraphNodeLayout.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 노드 안에서 성분을 잇는 핀의 시험이다(Docs/Design/NodeGraph 11.4.19절): 배치, 끌어 잇기, 끊기,
// 메뉴, 값 칸, 읽기 전용, 핀이 바뀌었을 때.

using namespace rocks;

namespace graph_canvas_inner_pins_tests_file {

using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphInnerLink;
using editor::GraphInnerPinRef;
using editor::GraphInnerPinRow;
using editor::GraphInnerPinSet;
using editor::GraphNodeElement;
using editor::GraphNodeInnerPins;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::GraphPinValueEditor;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestShaper;
using nodegraph::PinDirection;

namespace {

constexpr Vec2 InnerPinsViewport{1000, 700};
constexpr float InnerPinsTolerance = 1e-3f;

bool Inside(const Box2<float>& inner, const Box2<float>& outer) noexcept {
    return inner.min.x >= outer.min.x - InnerPinsTolerance &&
           inner.min.y >= outer.min.y - InnerPinsTolerance &&
           inner.max.x <= outer.max.x + InnerPinsTolerance &&
           inner.max.y <= outer.max.y + InnerPinsTolerance;
}

// 정한 노드의 첫 입력에 성분 셋, 첫 출력에 성분 둘을 둔다.
class InnerPinsProbe final : public GraphNodeInnerPins {
public:
    explicit InnerPinsProbe(Allocator& allocator) noexcept : links(allocator) {
    }

    bool HasInnerPins(const nodegraph::GraphNode& node) const noexcept override {
        return node.id == owner;
    }

    Result<void> ReadInnerPins(const nodegraph::GraphReadView&, const nodegraph::Graph&,
                               const nodegraph::GraphNode&,
                               GraphInnerPinSet& out) const noexcept override {
        if (fails) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const GraphInnerPinRow from{input, PinDirection::Input, inputs, {0.5f, 1.0f, 2.0f, 0.0f}};
        const GraphInnerPinRow to{output, PinDirection::Output, 2, {3.0f, 4.0f, 0.0f, 0.0f}};
        auto added = out.rows.TryPushBack(from);
        if (added) {
            added = out.rows.TryPushBack(to);
        }

        if (added) {
            added = out.links.TryAppend(links.View());
        }

        return added;
    }

    void Connect(Guid node, const GraphInnerLink& link) noexcept override {
        ++connects;
        lastNode = node;
        lastLink = link;
    }

    void Break(Guid node, const GraphInnerPinRef& pin) noexcept override {
        ++breaks;
        lastNode = node;
        lastPin = pin;
    }

    bool SetValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept override {
        ++sets;
        lastNode = node;
        lastPin = pin;
        lastValue = value;
        return takesValues;
    }

    GraphInnerPinRef In(uint8 component) const noexcept {
        return {input, PinDirection::Input, component};
    }

    GraphInnerPinRef Out(uint8 component) const noexcept {
        return {output, PinDirection::Output, component};
    }

    bool Add(uint8 from, uint8 to) noexcept {
        return static_cast<bool>(links.TryPushBack({input, from, output, to}));
    }

    Guid owner;
    Name input;
    Name output;
    uint32 inputs = 3;
    Array<GraphInnerLink> links;
    bool fails = false;
    bool takesValues = true;
    Guid lastNode;
    GraphInnerLink lastLink;
    GraphInnerPinRef lastPin;
    float lastValue = 0.0f;
    uint32 connects = 0;
    uint32 breaks = 0;
    uint32 sets = 0;
};

struct InnerPinsBench {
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
        auto madeProbe = SharedPtr<InnerPinsProbe>::TryMake(allocator, allocator);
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
            if (node == nullptr || node->Content().reroute || node->Content().inputs.IsEmpty() ||
                node->Content().outputs.IsEmpty() || node->Content().inputs[0].connected) {
                continue;
            }

            probe->owner = node->Content().node;
            probe->input = node->Content().inputs[0].key;
            probe->output = node->Content().outputs[0].key;
        }

        return !(probe->owner == Guid{}) && Refresh();
    }

    // 처리기를 다시 걸어 노드를 다시 채운다.
    bool Refresh() noexcept {
        Canvas().SetNodeInnerPins(SharedPtr<GraphNodeInnerPins>(probe));
        return Frame();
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
                   app.UpdatePaintCache(ui::Geometry::Root(InnerPinsViewport, {}), 1));
    }

    Vec2 CenterOf(const GraphInnerPinRef& pin) noexcept {
        const Optional<Box2<float>> box = Node().InnerPinBox(pin);
        CHECK(box);
        return box ? box->Center() : Vec2{};
    }

    // 노드 로컬의 점에 보낸다.
    bool Pointer(ui::PointerEventType type, Vec2 at,
                 input::MouseButton button = input::MouseButton::Left) noexcept {
        const Vec2 graph = Node().GraphPosition() + at;
        ui::PointerEvent event{
            type, Canvas().GetGeometry().render.Apply(Canvas().View().GraphToPanel(graph))};
        event.button = button;
        return static_cast<bool>(app.RoutePointer(event)) && Frame();
    }

    bool Drag(Vec2 from, Vec2 to) noexcept {
        return Pointer(ui::PointerEventType::Down, from) &&
               Pointer(ui::PointerEventType::Move, to) && Pointer(ui::PointerEventType::Up, to);
    }

    bool RightClick(Vec2 at) noexcept {
        return Pointer(ui::PointerEventType::Down, at, input::MouseButton::Right) &&
               Pointer(ui::PointerEventType::Up, at, input::MouseButton::Right);
    }

    GraphPinValueEditor* Editor(const GraphInnerPinRef& pin) noexcept {
        return static_cast<GraphPinValueEditor*>(Node().InnerPinValueEditor(pin));
    }

    // 값 칸에 text를 넣고 Enter를 누른다.
    bool Type(const GraphInnerPinRef& pin, StringView text) noexcept {
        GraphPinValueEditor* found = Editor(pin);
        if (found == nullptr || found->Numeric() == nullptr) {
            return false;
        }

        ui::EditableTextBox& box = *found->Numeric()->TextBox();
        if (!app.SetFocus(0, box.Editor(), ui::FocusCause::Pointer) ||
            !box.Editor().SetText(StringView())) {
            return false;
        }

        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])))) {
                return false;
            }
        }

        return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)) && Frame();
    }

    SystemAllocator allocator;
    Result<SharedPtr<GraphViewTestShaper>> shaper =
        SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    SharedPtr<GraphGalleryPage> page;
    SharedPtr<ui::Overlay> overlay;
    ui::Application app{allocator};
    SharedPtr<GraphForwardingModel> model;
    SharedPtr<InnerPinsProbe> probe;
};

} // namespace

// 안쪽 핀은 두 열의 경계에 붙고, 줄은 그만큼 높아진다.
TEST(GraphView_InnerPinsLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    GraphPinRowInput input;
    input.labelSize = Vec2{20, 10};
    GraphPinRowInput output = input;
    GraphNodeLayoutInput args;
    args.titleSize = Vec2{50, 12};
    args.inputs = Span<const GraphPinRowInput>(&input, 1);
    args.outputs = Span<const GraphPinRowInput>(&output, 1);
    GraphNodeLayout plain(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, args, plain));

    input.innerSize = Vec2{70, 60};
    output.innerSize = Vec2{80, 40};
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, args, layout));
    const Box2<float>& from = layout.inputs[0].inner;
    const Box2<float>& to = layout.outputs[0].inner;
    CHECK(math::Abs(from.max.x - layout.columnSplit) <= InnerPinsTolerance);
    CHECK(math::Abs(to.min.x - layout.columnSplit) <= InnerPinsTolerance);
    CHECK(math::Abs(from.Size().y - 60.0f) <= InnerPinsTolerance &&
          math::Abs(to.Size().x - 80.0f) <= InnerPinsTolerance);
    CHECK(Inside(from, layout.inputs[0].slot) && Inside(to, layout.outputs[0].slot));
    CHECK(from.min.x >= layout.inputs[0].label.max.x - InnerPinsTolerance);
    CHECK(to.max.x <= layout.outputs[0].label.min.x + InnerPinsTolerance);
    CHECK(layout.size.x >= plain.size.x + 150.0f - InnerPinsTolerance);
    CHECK(layout.size.y >= plain.size.y);

    input.innerSize = Vec2{-1, 4};
    CHECK(ComputeGraphNodeLayout(style, args, layout).Error() == ErrorCode::InvalidArgument);
}

TEST(GraphView_InnerPinsShowParts) {
    InnerPinsBench bench;
    REQUIRE(bench.Make());
    const InnerPinsProbe& probe = *bench.probe;
    const Box2<float> whole({0, 0}, bench.Node().Layout().size);
    float last = 0.0f;
    for (uint8 component = 0; component < 3; ++component) {
        const Optional<Box2<float>> box = bench.Node().InnerPinBox(probe.In(component));
        REQUIRE(box);
        CHECK(Inside(*box, whole) && box->min.y > last);
        last = box->max.y;
    }

    CHECK(!bench.Node().InnerPinBox(probe.In(3)) && !bench.Node().InnerPinBox(probe.Out(2)));
    CHECK(bench.CenterOf(probe.In(0)).x < bench.CenterOf(probe.Out(0)).x);

    // 바깥 핀이 비었으므로 입력의 값이 보인다. 출력의 값은 연결이 없을 때만 보인다.
    REQUIRE(bench.Editor(probe.In(2)) != nullptr && bench.Editor(probe.Out(1)) != nullptr);
    CHECK(*bench.Editor(probe.In(2))->Numeric()->Value() == 2.0);
    CHECK(*bench.Editor(probe.Out(1))->Numeric()->Value() == 4.0);
    REQUIRE(bench.probe->Add(2, 1) && bench.Refresh());
    CHECK(bench.Editor(probe.In(2)) != nullptr && bench.Editor(probe.Out(1)) == nullptr);
    CHECK(bench.Editor(probe.Out(0)) != nullptr);

    // 다른 노드에는 없다. 핀이 줄면 다시 만들고, 읽지 못하면 안쪽 핀 없이 보인다.
    for (usize index = 0; index < bench.Canvas().NodeElementCount(); ++index) {
        const GraphNodeElement& node = *bench.Canvas().NodeElementAt(index);
        CHECK(static_cast<bool>(node.InnerPinBox(probe.In(0))) ==
              (node.Content().node == probe.owner));
    }

    bench.probe->inputs = 1;
    REQUIRE(bench.Refresh());
    CHECK(bench.Node().InnerPinBox(probe.In(0)) && !bench.Node().InnerPinBox(probe.In(1)));
    bench.probe->fails = true;
    REQUIRE(bench.Refresh());
    CHECK(!bench.Node().InnerPinBox(probe.In(0)));
    bench.probe->fails = false;
    bench.Canvas().SetNodeInnerPins({});
    REQUIRE(bench.Frame());
    CHECK(!bench.Node().InnerPinBox(probe.In(0)));
}

// 어느 쪽에서 끌어도 입력에서 출력으로 가는 연결이다. 노드는 움직이지 않는다.
TEST(GraphView_InnerPinsConnect) {
    InnerPinsBench bench;
    REQUIRE(bench.Make());
    const InnerPinsProbe& probe = *bench.probe;
    const Vec2 place = bench.Node().GraphPosition();
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(1)), bench.CenterOf(probe.Out(0))));
    const GraphInnerLink forward{probe.input, 1, probe.output, 0};
    CHECK(probe.connects == 1u && probe.lastLink == forward && probe.lastNode == probe.owner);
    REQUIRE(bench.Drag(bench.CenterOf(probe.Out(1)), bench.CenterOf(probe.In(2))));
    const GraphInnerLink backward{probe.input, 2, probe.output, 1};
    CHECK(probe.connects == 2u && probe.lastLink == backward);

    // 같은 쪽, 빈 곳, 이미 있는 연결에는 하지 않는다.
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(0)), bench.CenterOf(probe.In(1))));
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(0)), Vec2{-40, -40}));
    REQUIRE(bench.probe->Add(1, 0) && bench.Refresh());
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(1)), bench.CenterOf(probe.Out(0))));
    CHECK(probe.connects == 2u);
    const Vec2 moved = bench.Node().GraphPosition();
    CHECK(moved.x == place.x && moved.y == place.y);

    // 끄는 사이 핀이 바뀌면 끌기는 끝난다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.CenterOf(probe.In(0))));
    bench.probe->inputs = 2;
    REQUIRE(bench.Refresh());
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.CenterOf(probe.Out(1))));
    CHECK(probe.connects == 2u);
}

// Alt를 누른 채 누르면 끊는다. 핀 그림의 메뉴도 끊는다.
TEST(GraphView_InnerPinsBreak) {
    InnerPinsBench bench;
    REQUIRE(bench.Make());
    const InnerPinsProbe& probe = *bench.probe;
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.probe->Add(0, 0) && bench.probe->Add(0, 1) && bench.Refresh());
    (void)bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt));
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(1)), bench.CenterOf(probe.In(1))));
    CHECK(probe.breaks == 0u);
    REQUIRE(bench.Drag(bench.CenterOf(probe.Out(1)), bench.CenterOf(probe.Out(1))));
    CHECK(probe.breaks == 1u && probe.lastPin == probe.Out(1));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));

    struct Case {
        GraphInnerPinRef pin;
        StringView label;
        bool isEnabled;
    };

    const Case cases[] = {{probe.In(0), "Break Connections", true},
                          {probe.Out(0), "Break Connection", true},
                          {probe.In(2), "Break Connections", false}};
    uint32 breaks = 1;
    for (const Case& each : cases) {
        REQUIRE(bench.RightClick(bench.CenterOf(each.pin)));
        ui::MenuPanel* panel = canvas.OpenedContextMenu();
        REQUIRE(panel != nullptr && panel->ChildCount() == 1u &&
                panel->ChildAt(0)->IsA<ui::MenuRow>());
        ui::MenuRow& row = ui::StaticElementCast<ui::MenuRow>(*panel->ChildAt(0));
        CHECK(row.LabelText() == each.label && row.IsEnabled() == each.isEnabled);
        if (each.isEnabled) {
            row.Invoke();
            ++breaks;
        }

        CHECK(probe.breaks == breaks && (!each.isEnabled || probe.lastPin == each.pin));
        canvas.CloseContextMenu();
        REQUIRE(bench.Frame());
    }

    // 처리기를 떼면 열린 메뉴도 닫힌다.
    REQUIRE(bench.RightClick(bench.CenterOf(probe.In(0))));
    REQUIRE(canvas.ContextMenuOpen());
    canvas.SetNodeInnerPins({});
    CHECK(!canvas.ContextMenuOpen());
}

TEST(GraphView_InnerPinsValues) {
    InnerPinsBench bench;
    REQUIRE(bench.Make());
    const InnerPinsProbe& probe = *bench.probe;
    REQUIRE(bench.Type(probe.In(1), "2.5"));
    CHECK(probe.sets == 1u && probe.lastPin == probe.In(1) && probe.lastValue == 2.5f);

    // 받지 않으면 앞 값으로 돌아간다.
    bench.probe->takesValues = false;
    REQUIRE(bench.Type(probe.Out(0), "9"));
    // 앞 칸은 초점을 잃을 때 제 값을 한 번 더 보낸다. 값이 같은 것은 받는 쪽이 버린다.
    CHECK(probe.sets == 3u && probe.lastPin == probe.Out(0));
    CHECK(*bench.Editor(probe.Out(0))->Numeric()->Value() == 3.0);
}

TEST(GraphView_InnerPinsReadOnly) {
    InnerPinsBench bench;
    REQUIRE(bench.Make());
    const InnerPinsProbe& probe = *bench.probe;
    REQUIRE(bench.probe->Add(0, 0));
    bench.model->readOnly = true;
    REQUIRE(bench.Refresh());
    REQUIRE(bench.Node().InnerPinBox(probe.In(1)));
    REQUIRE(bench.Drag(bench.CenterOf(probe.In(1)), bench.CenterOf(probe.Out(1))));
    CHECK(probe.connects == 0u && probe.breaks == 0u && probe.sets == 0u);
}

} // namespace graph_canvas_inner_pins_tests_file
