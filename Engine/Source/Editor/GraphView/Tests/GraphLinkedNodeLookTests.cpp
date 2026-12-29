#include "GraphLinkedNodeTestBench.h"
#include "GraphViewTestIconProbe.h"
#include "GraphViewTestLogs.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <GraphView/GraphNodeLayout.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 테두리 노드와 연결 노드의 배치·내용·그림 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V167–V169).

using namespace rocks;

namespace graph_linked_node_look_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using namespace rocks::editor::test::linked;
using editor::ComputeGraphNodeLayout;
using editor::GraphNodeElement;
using editor::GraphNodeForm;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeShape;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::test::GraphViewTestIconProbe;
using editor::test::GraphViewTestLogs;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr StringView MismatchWarning =
    "Graph node {Node} has pins that its registered shape cannot show; it is shown as a box";

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool Near(Vec2 a, Vec2 b) noexcept {
    return Near(a.x, b.x) && Near(a.y, b.y);
}

bool BoxIs(const Box2<float>& box, Vec2 min, Vec2 size) noexcept {
    return Near(box.min, min) && Near(box.Size(), size);
}

bool SameColor(const LinearColor& a, const LinearColor& b) noexcept {
    return Near(a.r, b.r) && Near(a.g, b.g) && Near(a.b, b.b) && Near(a.a, b.a);
}

// 입력 하나와 출력 하나인 노드의 배치 입력이다.
GraphNodeLayoutInput LinkedInput(GraphNodeForm form, const GraphPinRowInput (&row)[1]) noexcept {
    GraphNodeLayoutInput input;
    input.form = form;
    input.titleSize = {80, 14};
    input.inputs = row;
    input.outputs = row;
    return input;
}

// 노드 전체를 덮는 color인 상자를 그렸는가다.
bool PaintsWhole(const GraphNodeElement& element, LinearColor color,
                 Allocator& allocator) noexcept {
    ui::PaintList list(allocator);
    GraphViewTestIconProbe probe;
    list.SetVectorImageResolver(&probe);
    if (!element.OnPaint(list, 0)) {
        return false;
    }

    for (const ui::PaintBox& box : list.Boxes()) {
        if (SameColor(box.color, color) && Near(box.geometry.size, element.Layout().size)) {
            return true;
        }
    }

    return false;
}

// key인 그림의 가로 축이다(없으면 비었다).
Optional<Vec2> IconAxis(const GraphNodeElement& element, ui::VectorImageKey key,
                        Allocator& allocator) noexcept {
    ui::PaintList list(allocator);
    GraphViewTestIconProbe probe;
    list.SetVectorImageResolver(&probe);
    if (!element.OnPaint(list, 0)) {
        return {};
    }

    for (const ui::PaintBox& box : list.Boxes()) {
        if (box.resource == GraphViewTestIconProbe::ResourceOf(key)) {
            const ui::AffineTransform2D& placed = box.geometry.render;
            return placed.Apply(Vec2{1, 0}) - placed.Apply(Vec2{0, 0});
        }
    }

    return {};
}

} // namespace

TEST(GraphView_BorderNodeLayout) {
    SystemAllocator allocator;
    const GraphNodeStyle style;
    const GraphPinRowInput row[1] = {};
    GraphNodeLayoutInput input = LinkedInput(GraphNodeForm::Border, row);
    input.cornerRadius = 7.0f;
    input.icon = true;
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));

    // 테두리 12 안에 여백, 아이콘 16, 간격, 제목이다. 줄의 높이는 아이콘의 것이다.
    const float edge = style.borderNodeWidth;
    const auto& pad = style.borderNodePadding;
    const Vec2 body{pad.left + style.nodeIconSize + style.pinLabelGap + 80.0f + pad.right,
                    pad.top + style.nodeIconSize + pad.bottom};
    CHECK(BoxIs(layout.inside, {edge, edge}, body));
    CHECK(Near(layout.size, body + Vec2{edge * 2.0f, edge * 2.0f}));
    CHECK(Near(layout.cornerRadius, 7.0f));
    REQUIRE(layout.hasIcon);
    CHECK(BoxIs(layout.icon, {edge + pad.left, edge + pad.top},
                {style.nodeIconSize, style.nodeIconSize}));
    CHECK(Near(layout.titleText.min.x, layout.icon.max.x + style.pinLabelGap));
    CHECK(Near(layout.titleText.Center().y, layout.icon.Center().y));

    // 핀은 노드 전체이고 선은 좌우 가운데에 닿는다.
    REQUIRE(layout.inputs.Size() == 1 && layout.outputs.Size() == 1);
    CHECK(BoxIs(layout.inputs[0].widget, {0, 0}, layout.size));
    CHECK(Near(layout.inputs[0].endpoint, {0.0f, layout.size.y * 0.5f}));
    CHECK(Near(layout.outputs[0].endpoint, {layout.size.x, layout.size.y * 0.5f}));

    // 알약의 모서리는 높이의 절반이고, 띠와 오류 줄이 붙어도 그대로다.
    const Vec2 plain = layout.size;
    input.cornerRadius = 1000.0f;
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    CHECK(Near(layout.cornerRadius, plain.y * 0.5f));
    input.bannerSize = {50, 12};
    input.errorSize = {200, 18};
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    CHECK(Near(layout.cornerRadius, plain.y * 0.5f));
    REQUIRE(layout.hasBanner && layout.hasError);
    CHECK(Near(layout.size.y, plain.y + 12.0f + 18.0f));
    CHECK(Near(layout.inside.Size().x, 200.0f));
    CHECK(Near(layout.error.min.y, layout.banner.max.y));
    CHECK(Near(layout.error.max.y, layout.inside.max.y));

    // 아이콘도 글도 없으면 최소 폭이다.
    GraphNodeLayoutInput bare = LinkedInput(GraphNodeForm::Border, row);
    bare.titleSize = {};
    REQUIRE(ComputeGraphNodeLayout(style, bare, layout));
    CHECK(!layout.hasIcon && !layout.hasBanner && !layout.hasError);
    CHECK(Near(layout.inside.Size().x, style.borderNodeMinWidth));

    for (const float corner : {-1.0f, platform::PlatformMath::Infinity<float>()}) {
        input.cornerRadius = corner;
        CHECK(ComputeGraphNodeLayout(style, input, layout).Error() == ErrorCode::InvalidArgument);
    }
}

TEST(GraphView_LinkNodeLayout) {
    SystemAllocator allocator;
    const GraphNodeStyle style;
    const GraphPinRowInput row[1] = {};
    GraphNodeLayoutInput input = LinkedInput(GraphNodeForm::Link, row);
    input.icon = true;
    input.nestedIssue = true;
    input.errorSize = {61, 18};
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));

    // 제목의 크기와 상관없이 원이고, 오류 줄은 크기에 들지 않는다.
    const Vec2 size = style.linkNodeSize;
    CHECK(Near(layout.size, size));
    CHECK(Near(layout.cornerRadius, size.y * 0.5f));
    CHECK(Near(layout.inputs[0].endpoint, size * 0.5f));
    CHECK(Near(layout.outputs[0].endpoint, size * 0.5f));
    REQUIRE(layout.hasIcon && layout.hasError && layout.hasNestedIssue);
    CHECK(BoxIs(layout.icon, {0, 0}, size));
    CHECK(BoxIs(layout.error, {(size.x - 61.0f) * 0.5f, size.y}, {61, 18}));
    CHECK(Near(layout.nestedIssue.max.x, size.x) && Near(layout.nestedIssue.min.y, 0.0f));
}

// 상태는 테두리 노드이고 전이는 연결 노드다. 핀은 이름도 값도 없다.
TEST(GraphView_LinkedNodeContent) {
    LinkedBench linked;
    REQUIRE(linked.ok);
    // 이어지지 않은 상태의 입구도 값 칸이 없는지 본다.
    linked.bench.env.schema.pinValues = true;
    REQUIRE(linked.Start());
    const Guid nodes[] = {Entry, StateA, StateB, Lone, AToB, BToA};
    for (const Guid& node : nodes) {
        const GraphNodeElement* element = linked.Node(node);
        REQUIRE(element != nullptr);
        const editor::GraphNodeContent& content = element->Content();
        const bool link = node == AToB || node == BToA;
        CHECK(content.form == (link ? GraphNodeForm::Link : GraphNodeForm::Border));
        CHECK(content.ShowsTitle() == !link);
        CHECK(!content.formMismatch && !content.advancedArrow && !content.bodyArrow);
        CHECK(content.inputs.Size() == (node == Entry ? 0u : 1u));
        REQUIRE(content.outputs.Size() == 1);
        CHECK(content.outputs[0].name.IsEmpty());
        for (const editor::GraphNodePinContent& pin : content.inputs) {
            CHECK(pin.name.IsEmpty() && pin.value.info.kind == GraphPinValueKind::None);
        }
    }

    CHECK(Near(linked.Node(StateA)->Layout().cornerRadius, StateCorner));
}

// 끝을 보일 수 없는 연결 노드는 적힌 자리의 상자다. 문서가 그런 것이라 경고하지 않고, 지울 수 있다.
TEST(GraphView_BrokenLinksAreBoxes) {
    enum class Broken : uint8 {
        NoTarget,
        TwoTargets,
        LinkToLink
    };

    for (const Broken broken : {Broken::NoTarget, Broken::TwoTargets, Broken::LinkToLink}) {
        LinkedBench linked;
        REQUIRE(linked.ok);
        switch (broken) {
        case Broken::NoTarget:
            REQUIRE(linked.RemoveEdge(AToB, StateB));
            break;
        case Broken::TwoTargets:
            REQUIRE(linked.AddEdge(AToB, Lone));
            break;
        case Broken::LinkToLink:
            REQUIRE(linked.RemoveEdge(AToB, StateB) && linked.RemoveEdge(StateB, BToA));
            REQUIRE(linked.AddEdge(AToB, BToA));
            break;
        }

        GraphViewTestLogs logs;
        LogInstallScope installed(logs.logs);
        REQUIRE(linked.Start());
        const GraphNodeElement* element = linked.Node(AToB);
        REQUIRE(element != nullptr);
        CHECK(element->Content().form == GraphNodeForm::Box);
        CHECK(element->Content().ShowsTitle() && !element->Content().inputs[0].name.IsEmpty());
        CHECK(Near(element->GraphPosition(), PlaceStale));
        CHECK((linked.Node(BToA)->Content().form == GraphNodeForm::Box) ==
              (broken == Broken::LinkToLink));
        CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 0);

        const usize before = linked.NodeCount();
        const Guid chosen[] = {AToB};
        linked.Canvas().SetSelection(chosen);
        REQUIRE(linked.Canvas().DeleteSelection().IsSuccess());
        REQUIRE(linked.bench.Paint());
        CHECK(linked.Node(AToB) == nullptr && linked.NodeCount() < before);
    }
}

// 핀의 수가 꼴과 맞지 않는 종류는 등록의 잘못이다. 상자로 보이고 노드마다 한 번 알린다.
TEST(GraphView_MismatchedFormsWarnOnce) {
    LinkedBench linked;
    REQUIRE(linked.ok);
    constexpr Guid Sum = Id(220);
    GraphNodeShape border;
    border.form = GraphNodeForm::Border;
    TestEnv& env = linked.bench.env;
    REQUIRE(linked.visuals->SetNodeShape(env.domain, env.typeAdd, border));
    REQUIRE(linked.AddNode(Sum, env.typeAdd, {64, 448}));

    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    REQUIRE(linked.Start());
    const GraphNodeElement* element = linked.Node(Sum);
    REQUIRE(element != nullptr);
    CHECK(element->Content().form == GraphNodeForm::Box && element->Content().formMismatch);
    CHECK(element->Content().inputs.Size() == 2);
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 1);

    // 다시 채워도 되풀이하지 않는다.
    linked.Canvas().SetVisuals(linked.visuals);
    REQUIRE(linked.bench.Paint());
    CHECK(logs.Count(LogLevel::Warning, MismatchWarning) == 1);
}

TEST(GraphView_LinkedNodePaint) {
    LinkedBench linked;
    REQUIRE(linked.Start());
    Allocator& allocator = linked.bench.env.allocator;
    const GraphNodeStyle& style = linked.Canvas().NodeStyle();
    const GraphNodeElement* state = linked.Node(StateA);
    REQUIRE(state != nullptr);
    CHECK(PaintsWhole(*state, style.borderNodeColor, allocator));

    // 테두리에 올리면 그 노드의 테두리만 밝다. 본문에서는 밝지 않다.
    REQUIRE(linked.Move(linked.Border(StateA)));
    CHECK(PaintsWhole(*state, style.borderNodeHoverColor, allocator));
    CHECK(PaintsWhole(*linked.Node(StateB), style.borderNodeColor, allocator));
    REQUIRE(linked.Move(linked.Body(StateA)));
    CHECK(PaintsWhole(*state, style.borderNodeColor, allocator));

    // 연결 노드의 그림은 준 방향으로 돈다.
    GraphNodeElement arrow(allocator, SharedPtr<ui::TextShaper>(linked.bench.shaper));
    editor::GraphNodeContent content(allocator);
    content.form = GraphNodeForm::Link;
    content.presentation.icon = ui::VectorImageKey::FromPath("GraphView/PinFlow");
    content.presentation.badge = ui::VectorImageKey::FromPath("GraphView/PinData");
    REQUIRE(arrow.SetContent(Move(content), style));
    REQUIRE(arrow.Prepass(1.0f));
    REQUIRE(arrow.Arrange(ui::Geometry::Root(arrow.GetDesiredSize(), {})));
    CHECK(PaintsWhole(arrow, style.linkNodeColor, allocator));
    const ui::VectorImageKey icon = arrow.Content().presentation.icon;
    const Optional<Vec2> right = IconAxis(arrow, icon, allocator);
    REQUIRE(right);
    CHECK(Near(*right, {1, 0}));
    arrow.SetLinkDirection({0, 1});
    const Optional<Vec2> down = IconAxis(arrow, icon, allocator);
    REQUIRE(down);
    CHECK(Near(*down, {0, 1}));

    // 구석의 작은 표시는 돌지 않는다.
    const Optional<Vec2> badge = IconAxis(arrow, arrow.Content().presentation.badge, allocator);
    REQUIRE(badge);
    CHECK(Near(*badge, {1, 0}));
}

} // namespace graph_linked_node_look_tests_file
