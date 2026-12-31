#include "../../../Runtime/NodeGraph/Tests/NodeGraphMutatorTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <GraphView/GraphNodeLayout.h>
#include <GraphView/GraphVisualRegistry.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphReadView.h>
#include <TestSupport/Test.h>

// 노드 기본 시각의 순수 계산 시험이다(Docs/Design/NodeGraph 11.4절 NG5b): 배치식(줄 높이·폭·끝점·
// 띠·오류·화살표·편집기·거부), 시각 등록 테이블 조회 순서, 노드 내용(보일 핀·표시 방식·고급
// 핀·고아·자리 노드·핀 목록 실패·비활성·진단 마커).

using namespace rocks;

namespace graph_node_content_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::BuildGraphNodeContent;
using editor::ComputeGraphNodeLayout;
using editor::GraphDomainVisuals;
using editor::GraphNodeContent;
using editor::GraphNodeContentInput;
using editor::GraphNodeIssue;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodePinContent;
using editor::GraphNodeStyle;
using editor::GraphPinRowInput;
using editor::GraphPinVisibility;
using editor::GraphVisualRegistry;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr LinearColor FloatColor{0.357667f, 1.0f, 0.06f, 1.0f};
constexpr LinearColor VectorColor{1.0f, 0.591255f, 0.016512f, 1.0f};

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool Near(Vec2 a, Vec2 b) noexcept {
    return Near(a.x, b.x) && Near(a.y, b.y);
}

bool SameColor(LinearColor a, LinearColor b) noexcept {
    return Near(a.r, b.r) && Near(a.g, b.g) && Near(a.b, b.b) && Near(a.a, b.a);
}

bool BoxIs(const Box2<float>& box, Vec2 min, Vec2 max) noexcept {
    return Near(box.min, min) && Near(box.max, max);
}

bool TextIs(const Text& text, StringView expected) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == expected;
}

// 시험 도메인 색 테이블이다(Float·Vector 두 타입).
struct VisualBench {
    explicit VisualBench(TestEnv& env) noexcept : visuals(env.allocator) {
        GraphDomainVisuals domain;
        domain.domain = env.domain;
        domain.pinTypeColors = Span<const LinearColor>(colors);
        ok = static_cast<bool>(visuals.RegisterDomain(domain));
    }

    LinearColor colors[2] = {FloatColor, VectorColor};
    GraphVisualRegistry visuals;
    bool ok = false;
};

// 노드 하나의 내용을 만든다(간선은 그래프에서 모은다).
struct ContentBench {
    ContentBench(TestEnv& env, const GraphDocument& document, const GraphDocumentLayout* layout,
                 const GraphVisualRegistry& visuals) noexcept
        : env_(env), document_(document), layout_(layout), visuals_(visuals),
          edgesIn_(env.allocator), edgesOut_(env.allocator) {
    }

    Result<void> Build(Guid graphId, Guid nodeId, GraphPinVisibility visibility,
                       GraphNodeContent& out,
                       GraphDiagnosticSeverity severity = GraphDiagnosticSeverity::Info,
                       StringView message = {}) noexcept {
        const Graph* graph = nullptr;
        for (const Graph& candidate : document_.graphs) {
            if (candidate.id == graphId) {
                graph = &candidate;
            }
        }

        if (graph == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const GraphNode* node = nullptr;
        for (const GraphNode& candidate : graph->nodes) {
            if (candidate.id == nodeId) {
                node = &candidate;
            }
        }

        if (node == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        edgesIn_.Clear();
        edgesOut_.Clear();
        for (const GraphEdge& edge : graph->edges) {
            if (edge.toNode == nodeId && !edgesIn_.TryPushBack(edge)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (edge.fromNode == nodeId && !edgesOut_.TryPushBack(edge)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        const NodeLayout* nodeLayout = nullptr;
        if (layout_ != nullptr) {
            for (const GraphLayout& entry : layout_->graphs) {
                for (const NodeLayout& candidate : entry.nodes) {
                    if (entry.graph == graphId && candidate.node == nodeId) {
                        nodeLayout = &candidate;
                    }
                }
            }
        }

        const GraphReadView view(document_, env_.registry);
        const GraphNodeContentInput input{view,     *graph,     *node,           nodeLayout,
                                          visuals_, visibility, edgesIn_.View(), edgesOut_.View(),
                                          severity, message};
        return BuildGraphNodeContent(env_.allocator, input, out);
    }

    TestEnv& env_;
    const GraphDocument& document_;
    const GraphDocumentLayout* layout_;
    const GraphVisualRegistry& visuals_;
    Array<GraphEdge> edgesIn_;
    Array<GraphEdge> edgesOut_;
};

bool PinIs(const GraphNodePinContent& pin, Name key, bool connected, bool orphan) noexcept {
    return pin.key == key && pin.connected == connected && pin.orphan == orphan;
}

} // namespace

// 배치식(기대값은 스타일 상수에서 계산 — 11.4.10절 ME0): 제목 50 × 12, 입력 데이터 핀(이름 20 ×
// 10), 출력 흐름 핀(이름 없음). 핀 줄 높이 = max(pinRowMinHeight, slot 위 + 안쪽 + 내용 + 안쪽 +
// slot 아래)이고 위젯은 줄 안 세로 가운데다. 끝점은 입력 x = slot 왼쪽 + 안쪽·출력 x = 폭 − slot
// 오른쪽 − 안쪽이고 위젯 세로 중앙이다. 폭은 최소 폭 이상이고 남는 폭은 입력 열이 갖는다.
TEST(GraphView_NodeLayoutRows) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const Vec2 label{20, 10};
    const Vec2 titleText{50, 12};
    const GraphPinRowInput inputs[] = {{label, {}, PinKind::Data}};
    const GraphPinRowInput outputs[] = {{{}, {}, PinKind::Flow}};
    GraphNodeLayoutInput input;
    input.titleSize = titleText;
    input.inputs = inputs;
    input.outputs = outputs;
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));

    const editor::GraphMargin& title = style.titlePadding;
    const editor::GraphMargin& in = style.inputPinPadding;
    const editor::GraphMargin& out = style.outputPinPadding;
    const float inset = style.pinWidgetInset;
    const float gap = style.pinLabelGap;
    const Vec2 dataIcon = style.dataPinIconSize;
    const Vec2 flowIcon = style.flowPinIconSize;
    const float titleHeight = title.top + titleText.y + title.bottom;
    const float inputContentWidth = dataIcon.x + gap + label.x;
    const float outputContentWidth = flowIcon.x + gap;
    const float inputWidth = in.left + inset * 2.0f + inputContentWidth + in.right;
    const float outputWidth = out.left + inset * 2.0f + outputContentWidth + out.right;
    const float width =
        math::Max(math::Max(style.minNodeWidth, title.left + titleText.x + title.right),
                  inputWidth + outputWidth);
    const float pinTop = titleHeight + style.pinAreaVerticalPadding;
    const float inputContentHeight = math::Max(dataIcon.y, label.y);
    const float inputNatural = in.top + inset * 2.0f + inputContentHeight + in.bottom;
    const float inputSlot = math::Max(style.pinRowMinHeight, inputNatural);
    const float inputWidgetTop = pinTop + in.top + (inputSlot - inputNatural) * 0.5f;
    const float inputWidgetHeight = inset * 2.0f + inputContentHeight;
    const float inputMiddle = inputWidgetTop + inputWidgetHeight * 0.5f;
    const float outputNatural = out.top + inset * 2.0f + flowIcon.y + out.bottom;
    const float outputSlot = math::Max(style.pinRowMinHeight, outputNatural);
    const float outputWidgetTop = pinTop + out.top + (outputSlot - outputNatural) * 0.5f;
    const float outputWidgetHeight = inset * 2.0f + flowIcon.y;
    const float outputMiddle = outputWidgetTop + outputWidgetHeight * 0.5f;
    const float pinBottom =
        pinTop + math::Max(inputSlot, outputSlot) + style.pinAreaVerticalPadding;

    // 기본 스타일에서 이름만 있는 줄은 최소 높이를 타고 위젯이 줄 세로 가운데다(MEG4 — 이 단언이
    // 없으면 아래 기대값이 최소 높이 없이도 맞을 수 있다).
    CHECK(inputNatural < style.pinRowMinHeight && outputNatural < style.pinRowMinHeight);
    CHECK(Near(layout.inputs.IsEmpty() ? 0.0f : layout.inputs[0].slot.Size().y,
               style.pinRowMinHeight));
    CHECK(math::Abs(inputWidgetTop - (pinTop + in.top)) > Tolerance);
    CHECK(Near(layout.size, {width, pinBottom}));
    CHECK(BoxIs(layout.title, {0, 0}, {width, titleHeight}));
    CHECK(BoxIs(layout.titleText, {title.left, title.top},
                {title.left + titleText.x, title.top + titleText.y}));
    CHECK(BoxIs(layout.pinArea, {0, titleHeight}, {width, pinBottom}));
    CHECK(Near(layout.columnSplit, width - outputWidth));
    REQUIRE(layout.inputs.Size() == 1);
    REQUIRE(layout.outputs.Size() == 1);
    CHECK(BoxIs(layout.inputs[0].slot, {0, pinTop}, {inputWidth, pinTop + inputSlot}));
    CHECK(BoxIs(layout.inputs[0].widget, {in.left, inputWidgetTop},
                {in.left + inset * 2.0f + inputContentWidth, inputWidgetTop + inputWidgetHeight}));
    const float iconLeft = in.left + inset;
    CHECK(BoxIs(layout.inputs[0].icon, {iconLeft, inputMiddle - dataIcon.y * 0.5f},
                {iconLeft + dataIcon.x, inputMiddle + dataIcon.y * 0.5f}));
    const float labelLeft = iconLeft + dataIcon.x + gap;
    CHECK(BoxIs(layout.inputs[0].label, {labelLeft, inputMiddle - label.y * 0.5f},
                {labelLeft + label.x, inputMiddle + label.y * 0.5f}));
    CHECK(Near(layout.inputs[0].endpoint, {iconLeft, inputMiddle}));
    const float outputRight = width - out.right;
    CHECK(BoxIs(layout.outputs[0].widget,
                {outputRight - inset * 2.0f - outputContentWidth, outputWidgetTop},
                {outputRight, outputWidgetTop + outputWidgetHeight}));
    CHECK(BoxIs(layout.outputs[0].icon,
                {outputRight - inset - flowIcon.x, outputMiddle - flowIcon.y * 0.5f},
                {outputRight - inset, outputMiddle + flowIcon.y * 0.5f}));
    CHECK(Near(layout.outputs[0].endpoint, {outputRight - inset, outputMiddle}));
    CHECK(!layout.hasBanner && !layout.hasError && !layout.hasAdvancedArrow);

    // 띠·오류·화살표 줄이 핀 영역 아래에 차례로 붙는다.
    const Vec2 bannerText{30, 10};
    const Vec2 errorRow{40, 14};
    input.bannerSize = bannerText;
    input.errorSize = errorRow;
    input.advancedArrow = true;
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    CHECK(layout.hasBanner && layout.hasError && layout.hasAdvancedArrow);
    const float banner = style.bannerHorizontalPadding;
    CHECK(BoxIs(layout.banner, {banner, pinBottom}, {width - banner, pinBottom + bannerText.y}));
    const float errorTop = pinBottom + bannerText.y;
    CHECK(BoxIs(layout.error, {0, errorTop}, {width, errorTop + errorRow.y}));
    const editor::GraphMargin& arrow = style.advancedArrowPadding;
    const float arrowTop = errorTop + errorRow.y + arrow.top;
    CHECK(BoxIs(layout.advancedArrow, {arrow.left, arrowTop},
                {width - arrow.right, arrowTop + style.advancedArrowHeight}));
    CHECK(Near(layout.size, {width, arrowTop + style.advancedArrowHeight + arrow.bottom}));
    // 핀 영역은 아래 줄이 붙어도 그대로다.
    CHECK(BoxIs(layout.pinArea, {0, titleHeight}, {width, pinBottom}));

    // 기본값 편집기는 이름 뒤 간격 다음이고 줄 높이·열 폭을 키운다. 입력 열만 있으면 열 경계는
    // 노드 폭이다.
    const Vec2 editorSize{30, 20};
    const GraphPinRowInput edited[] = {{label, editorSize, PinKind::Data}};
    input = {};
    input.inputs = edited;
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    const float editedTop = title.top + title.bottom + style.pinAreaVerticalPadding;
    const float editedContentHeight = math::Max(inputContentHeight, editorSize.y);
    const float editedNatural = in.top + inset * 2.0f + editedContentHeight + in.bottom;
    const float editedSlot = math::Max(style.pinRowMinHeight, editedNatural);
    // 편집기가 있는 줄은 최소 높이보다 높다.
    CHECK(editedNatural > style.pinRowMinHeight);
    const float editedSlotWidth =
        in.left + inset * 2.0f + inputContentWidth + gap + editorSize.x + in.right;
    CHECK(BoxIs(layout.inputs[0].slot, {0, editedTop}, {editedSlotWidth, editedTop + editedSlot}));
    const float editedWidgetTop = editedTop + in.top + (editedSlot - editedNatural) * 0.5f;
    const float editedMiddle = editedWidgetTop + (inset * 2.0f + editedContentHeight) * 0.5f;
    const float editorLeft = labelLeft + label.x + gap;
    CHECK(BoxIs(layout.inputs[0].editor, {editorLeft, editedMiddle - editorSize.y * 0.5f},
                {editorLeft + editorSize.x, editedMiddle + editorSize.y * 0.5f}));
    CHECK(Near(layout.columnSplit, layout.size.x));
    CHECK(layout.size.x >= style.minNodeWidth);

    // 출력 열만 있으면 열 경계는 0이다.
    input = {};
    input.outputs = outputs;
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    CHECK(Near(layout.columnSplit, 0.0f));

    // 음수 크기와 핀 줄 상한.
    const GraphPinRowInput negative[] = {{{-1, 10}, {}, PinKind::Data}};
    input.inputs = negative;
    auto rejected = ComputeGraphNodeLayout(style, input, layout);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    Array<GraphPinRowInput> many(allocator);
    REQUIRE(many.TryResize(MaxPinsPerNode + 1));
    input.inputs = many.View();
    auto capped = ComputeGraphNodeLayout(style, input, layout);
    CHECK(!capped && capped.Error() == ErrorCode::CapacityExceeded);
}

// 설명 줄은 이름 바로 아래이고, 그 높이만큼 핀이 내려간다. 높이는 격자 간격의 배수로 올려 핀이
// 격자에서 벗어나지 않는다. 폭은 두 줄 가운데 넓은 쪽이다.
TEST(GraphView_NodeLayoutTitleDetails) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    const Vec2 titleText{50, 12};
    const GraphPinRowInput inputs[] = {{{20, 10}, {}, PinKind::Data}};
    GraphNodeLayoutInput input;
    input.titleSize = titleText;
    input.inputs = inputs;
    GraphNodeLayout plain(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, plain));

    const editor::GraphMargin& title = style.titlePadding;
    const struct {
        Vec2 size;
        float added;
    } cases[] = {{{40, 1}, 16.0f}, {{40, 16}, 16.0f}, {{400, 17}, 32.0f}};
    for (const auto& item : cases) {
        input.titleDetailsSize = item.size;
        GraphNodeLayout layout(allocator);
        REQUIRE(ComputeGraphNodeLayout(style, input, layout));
        const float top = title.top + titleText.y;
        CHECK(Near(layout.titleText.min, plain.titleText.min));
        CHECK(BoxIs(layout.titleDetails, {title.left, top},
                    {title.left + item.size.x, top + item.size.y}));
        CHECK(Near(layout.title.Size().y, plain.title.Size().y + item.added));
        CHECK(Near(layout.inputs[0].endpoint.y, plain.inputs[0].endpoint.y + item.added));
        CHECK(layout.size.x >= title.left + item.size.x + title.right - Tolerance);
    }

    input.titleDetailsSize = {40, -1};
    GraphNodeLayout layout(allocator);
    auto rejected = ComputeGraphNodeLayout(style, input, layout);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

// 도메인이 적은 설명 줄은 이름과 따로 온다. 없으면 빈 글이다.
TEST(GraphView_NodeContentTitleDetails) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    VisualBench bench(env);
    REQUIRE(bench.ok);
    ContentBench content(env, sample.document, &sample.layout, bench.visuals);
    GraphNodeContent add(env.allocator);
    REQUIRE(content.Build(SampleMain, SampleAdd, GraphPinVisibility::All, add));
    CHECK(add.titleDetails.IsEmpty());

    env.schema.nodeTitle = "'Gloss'";
    env.schema.nodeDetails = "Param (0.5)";
    REQUIRE(content.Build(SampleMain, SampleAdd, GraphPinVisibility::All, add));
    CHECK(TextIs(add.title, "'Gloss'"));
    CHECK(TextIs(add.titleDetails, "Param (0.5)"));
}

// 시각 등록 테이블: 노드 종류 → 도메인 → 공통 기본 순서, 흐름·wildcard·테이블 밖 타입, 거부.
TEST(GraphView_VisualRegistryLookup) {
    TestEnv env;
    REQUIRE(env.ready);
    VisualBench bench(env);
    REQUIRE(bench.ok);
    GraphVisualRegistry& visuals = bench.visuals;

    CHECK(SameColor(visuals.PinColor(env.domain, PinKind::Data, TestFloatType), FloatColor));
    CHECK(SameColor(visuals.PinColor(env.domain, PinKind::Data, TestVectorType), VectorColor));
    CHECK(SameColor(visuals.PinColor(env.domain, PinKind::Data, TestFlowType),
                    editor::GraphDefaultPinColor));
    CHECK(SameColor(visuals.PinColor(env.domain, PinKind::Flow, TestFlowType),
                    editor::GraphFlowPinColor));
    CHECK(SameColor(visuals.PinColor(env.domain, PinKind::Data, UnresolvedPinType),
                    editor::GraphWildcardPinColor));

    // 제목색: 종류별 → 도메인 기본 → 공통 기본(미등록 도메인).
    const LinearColor addColor{0.2f, 0.6f, 0.2f, 1.0f};
    REQUIRE(visuals.SetNodeTitleColor(env.domain, env.typeAdd, addColor));
    CHECK(SameColor(visuals.NodeTitleColor(env.domain, env.typeAdd), addColor));
    CHECK(SameColor(visuals.NodeTitleColor(env.domain, env.typeSequence),
                    editor::GraphDefaultNodeTitleColor));
    const Name other = env.Intern("Other");
    CHECK(
        SameColor(visuals.NodeTitleColor(other, env.typeAdd), editor::GraphDefaultNodeTitleColor));
    CHECK(SameColor(visuals.PinColor(other, PinKind::Data, TestFloatType),
                    editor::GraphDefaultPinColor));

    // 거부: 같은 도메인, 빈 도메인, 범위 밖 비율, 미등록 도메인 제목색, 빈 종류.
    GraphDomainVisuals again;
    again.domain = env.domain;
    auto duplicate = visuals.RegisterDomain(again);
    CHECK(!duplicate && duplicate.Error() == ErrorCode::AlreadyExists);
    auto empty = visuals.RegisterDomain(GraphDomainVisuals{});
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    GraphDomainVisuals fraction;
    fraction.domain = other;
    fraction.hoverDeemphasisDarkFraction = 1.5f;
    auto outside = visuals.RegisterDomain(fraction);
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
    auto unknown = visuals.SetNodeTitleColor(other, env.typeAdd, addColor);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    auto blank = visuals.SetNodeTitleColor(env.domain, Name(), addColor);
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument);
    CHECK(visuals.DomainCount() == 1);
}

TEST(GraphView_VisualRegistryNodeShapes) {
    TestEnv env;
    REQUIRE(env.ready);
    VisualBench bench(env);
    REQUIRE(bench.ok);
    GraphVisualRegistry& visuals = bench.visuals;
    CHECK(visuals.NodeShape(env.domain, env.typeAdd).form == editor::GraphNodeForm::Box);
    editor::GraphNodeShape shape;
    shape.form = editor::GraphNodeForm::Border;
    shape.cornerRadius = 7.0f;
    shape.icon = ui::VectorImageKey::FromPath("GraphView/Test");
    REQUIRE(visuals.SetNodeShape(env.domain, env.typeAdd, shape));
    const editor::GraphNodeShape found = visuals.NodeShape(env.domain, env.typeAdd);
    CHECK(found.form == editor::GraphNodeForm::Border && found.cornerRadius == 7.0f &&
          found.icon == shape.icon);
    CHECK(visuals.NodeShape(env.domain, env.typeSequence).form == editor::GraphNodeForm::Box);
    const Name other = env.Intern("Other");
    CHECK(visuals.NodeShape(other, env.typeAdd).form == editor::GraphNodeForm::Box);

    // 다시 주면 바꾼다. 잘못된 것은 거부하고 앞의 것을 둔다.
    auto unknown = visuals.SetNodeShape(other, env.typeAdd, shape);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    auto blank = visuals.SetNodeShape(env.domain, Name(), shape);
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument);
    shape.cornerRadius = -1.0f;
    auto negative = visuals.SetNodeShape(env.domain, env.typeAdd, shape);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    shape.cornerRadius = 2.0f;
    shape.form = editor::GraphNodeForm::Link;
    REQUIRE(visuals.SetNodeShape(env.domain, env.typeAdd, shape));
    CHECK(visuals.NodeShape(env.domain, env.typeAdd).form == editor::GraphNodeForm::Link);
}

// 핀별 색(개정 37 — UE 머티리얼 마스크 핀): (종류, 열쇠) 색이 타입 색보다 앞서고 다른 종류·열쇠는
// 타입 규칙이다. Fixed 연결선은 타입 색 테이블 → 고정 색, OutputPin 방식은 타입 색 테이블을 보지
// 않는다. 노드 내용 builder가 핀별 색을 쓴다.
TEST(GraphView_VisualRegistryPinKeyAndWireTypeColors) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    VisualBench bench(env);
    REQUIRE(bench.ok);
    GraphVisualRegistry& visuals = bench.visuals;

    const LinearColor red{1.0f, 0.0f, 0.0f, 1.0f};
    const LinearColor green{0.0f, 1.0f, 0.0f, 1.0f};
    REQUIRE(visuals.SetPinColor(env.domain, env.typeAdd, env.pinB, red));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinB, PinKind::Data, TestFloatType, false),
        red));
    // 다른 열쇠·다른 종류는 타입 규칙이다.
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinA, PinKind::Data, TestFloatType, false),
        FloatColor));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, false),
                    VectorColor));
    // 흐름 핀도 핀별 색이 있으면 그 색이다.
    REQUIRE(visuals.SetPinColor(env.domain, env.typeSequence, env.pinA, green));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinA, PinKind::Flow,
                                     TestFlowType, false),
                    green));
    // 다시 주면 바뀐다.
    REQUIRE(visuals.SetPinColor(env.domain, env.typeAdd, env.pinB, green));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinB, PinKind::Data, TestFloatType, false),
        green));

    // 거부: 미등록 도메인, 빈 종류·열쇠.
    const Name other = env.Intern("Other");
    auto unknown = visuals.SetPinColor(other, env.typeAdd, env.pinB, red);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    auto blankType = visuals.SetPinColor(env.domain, Name(), env.pinB, red);
    CHECK(!blankType && blankType.Error() == ErrorCode::InvalidArgument);
    auto blankKey = visuals.SetPinColor(env.domain, env.typeAdd, Name(), red);
    CHECK(!blankKey && blankKey.Error() == ErrorCode::InvalidArgument);
    // 미등록 도메인의 핀별 조회는 공통 기본이다.
    CHECK(SameColor(
        visuals.PinColor(other, env.typeAdd, env.pinB, PinKind::Data, TestFloatType, false),
        editor::GraphDefaultPinColor));

    // 노드 내용 builder: Add의 B 핀은 핀별 색, A 핀은 타입 색이다.
    ContentBench content(env, sample.document, &sample.layout, visuals);
    GraphNodeContent add(env.allocator);
    REQUIRE(content.Build(SampleMain, SampleAdd, GraphPinVisibility::All, add));
    REQUIRE(add.inputs.Size() >= 2);
    CHECK(SameColor(add.inputs[0].color, FloatColor));
    CHECK(SameColor(add.inputs[1].color, green));

    // Fixed 연결선: 타입 색 테이블의 타입은 그 색, 그 밖은 고정 색이다.
    const LinearColor white{1.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor purple{0.64f, 0.06f, 0.96f, 1.0f};
    const editor::GraphPinTypeColor wireColors[] = {{TestVectorType, purple}};
    GraphDomainVisuals fixed;
    fixed.domain = other;
    fixed.wireColorMode = editor::GraphWireColorMode::Fixed;
    fixed.wireColor = white;
    fixed.wireTypeColors = wireColors;
    REQUIRE(visuals.RegisterDomain(fixed));
    CHECK(SameColor(visuals.WireColor(other, PinKind::Data, TestVectorType, UnresolvedPinType),
                    purple));
    CHECK(SameColor(visuals.WireColor(other, PinKind::Data, TestFloatType, UnresolvedPinType),
                    white));

    // OutputPin 방식은 타입 색 테이블을 보지 않는다(출력 핀 색).
    const Name third = env.Intern("Third");
    GraphDomainVisuals outputPin;
    outputPin.domain = third;
    outputPin.pinTypeColors = Span<const LinearColor>(bench.colors);
    outputPin.wireTypeColors = wireColors;
    REQUIRE(visuals.RegisterDomain(outputPin));
    CHECK(SameColor(visuals.WireColor(third, PinKind::Data, TestVectorType, UnresolvedPinType),
                    VectorColor));

    // 같은 타입 두 번은 InvalidArgument이고 등록하지 않는다.
    const editor::GraphPinTypeColor twice[] = {{TestFloatType, white}, {TestFloatType, purple}};
    GraphDomainVisuals clash;
    clash.domain = env.Intern("Clash");
    clash.wireColorMode = editor::GraphWireColorMode::Fixed;
    clash.wireTypeColors = twice;
    auto duplicated = visuals.RegisterDomain(clash);
    CHECK(!duplicated && duplicated.Error() == ErrorCode::InvalidArgument);
    CHECK(visuals.DomainCount() == 3);
}

// 연결 상태별 핀 색(개정 38 — UE Substrate 핀): 현재 상태 색이 Always보다 앞서고, (종류, 핀 타입)
// 색은 열쇠 색 뒤·연결 안 된 타입 색 앞이며, 연결 안 된 타입 색은 연결된 핀에 쓰이지 않는다.
// Fixed 연결선은 출력 타입 → 입력 타입 → 고정 색, OutputPin 방식은 입력 타입을 보지 않는다.
// 노드 내용 builder가 연결 상태를 넘긴다.
TEST(GraphView_VisualRegistryPinColorStates) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);

    const LinearColor white{1.0f, 1.0f, 1.0f, 1.0f};
    const LinearColor purple{0.64f, 0.06f, 0.96f, 1.0f};
    const LinearColor blue{0.0f, 0.5f, 1.0f, 1.0f};
    const LinearColor green{0.0f, 1.0f, 0.0f, 1.0f};
    const LinearColor yellow{1.0f, 1.0f, 0.0f, 1.0f};
    const editor::GraphPinTypeColor unconnected[] = {{TestVectorType, purple}};
    const editor::GraphPinTypeColor wireColors[] = {{TestVectorType, purple}};
    LinearColor colors[2] = {FloatColor, VectorColor};
    GraphVisualRegistry visuals(env.allocator);
    GraphDomainVisuals domain;
    domain.domain = env.domain;
    domain.pinTypeColors = Span<const LinearColor>(colors);
    domain.wireColorMode = editor::GraphWireColorMode::Fixed;
    domain.wireColor = white;
    domain.wireTypeColors = wireColors;
    domain.unconnectedPinTypeColors = unconnected;
    REQUIRE(visuals.RegisterDomain(domain));

    // 연결 안 된 타입 색: 연결 안 된 데이터 핀만이다(연결된 핀·다른 타입·흐름 핀은 타입 규칙).
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinA, PinKind::Data, TestVectorType, false),
        purple));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinA, PinKind::Data, TestVectorType, true),
        VectorColor));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinA, PinKind::Data, TestFloatType, false),
        FloatColor));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinA, PinKind::Flow, TestVectorType, false),
        editor::GraphFlowPinColor));

    // (종류, 핀 타입) 색은 연결 상태와 상관없이 연결 안 된 타입 색보다 앞선다(다른 종류는 그대로).
    REQUIRE(visuals.SetNodePinTypeColor(env.domain, env.typeSequence, TestVectorType, yellow));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, false),
                    yellow));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, true),
                    yellow));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinB, PinKind::Data, TestVectorType, false),
        purple));

    // 열쇠 색: Connected는 연결됐을 때만, Unconnected는 안 됐을 때만, Always는 둘 다이고 현재
    // 상태 색이 Always보다 앞선다. 열쇠 색은 (종류, 핀 타입) 색보다 앞선다.
    REQUIRE(visuals.SetPinColor(env.domain, env.typeSequence, env.pinB, blue,
                                editor::GraphPinColorState::Connected));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, true),
                    blue));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, false),
                    yellow));
    REQUIRE(visuals.SetPinColor(env.domain, env.typeSequence, env.pinB, green));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, true),
                    blue));
    CHECK(SameColor(visuals.PinColor(env.domain, env.typeSequence, env.pinB, PinKind::Data,
                                     TestVectorType, false),
                    green));
    REQUIRE(visuals.SetPinColor(env.domain, env.typeAdd, env.pinB, yellow,
                                editor::GraphPinColorState::Unconnected));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinB, PinKind::Data, TestVectorType, false),
        yellow));
    CHECK(SameColor(
        visuals.PinColor(env.domain, env.typeAdd, env.pinB, PinKind::Data, TestVectorType, true),
        VectorColor));

    // SetNodePinTypeColor 거부: 미등록 도메인 NotFound, 빈 종류 InvalidArgument.
    const Name other = env.Intern("Other");
    auto unknown = visuals.SetNodePinTypeColor(other, env.typeAdd, TestVectorType, yellow);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
    auto blank = visuals.SetNodePinTypeColor(env.domain, Name(), TestVectorType, yellow);
    CHECK(!blank && blank.Error() == ErrorCode::InvalidArgument);

    // Fixed 연결선: 출력 타입이 앞서고, 없으면 입력 타입, 둘 다 없으면 고정 색이다.
    CHECK(SameColor(visuals.WireColor(env.domain, PinKind::Data, TestFloatType, TestVectorType),
                    purple));
    CHECK(SameColor(visuals.WireColor(env.domain, PinKind::Data, TestVectorType, TestFloatType),
                    purple));
    CHECK(SameColor(visuals.WireColor(env.domain, PinKind::Data, TestFloatType, TestFloatType),
                    white));
    CHECK(SameColor(visuals.WireColor(env.domain, PinKind::Data, TestFloatType, UnresolvedPinType),
                    white));

    // OutputPin 방식은 입력 타입을 보지 않는다(출력 핀 색).
    GraphDomainVisuals outputPin;
    outputPin.domain = other;
    outputPin.pinTypeColors = Span<const LinearColor>(colors);
    outputPin.wireTypeColors = wireColors;
    REQUIRE(visuals.RegisterDomain(outputPin));
    CHECK(SameColor(visuals.WireColor(other, PinKind::Data, TestFloatType, TestVectorType),
                    FloatColor));

    // 연결 안 된 타입 색에 같은 타입 두 번은 InvalidArgument이고 등록하지 않는다.
    const editor::GraphPinTypeColor twice[] = {{TestFloatType, white}, {TestFloatType, purple}};
    GraphDomainVisuals clash;
    clash.domain = env.Intern("Clash");
    clash.unconnectedPinTypeColors = twice;
    auto duplicated = visuals.RegisterDomain(clash);
    CHECK(!duplicated && duplicated.Error() == ErrorCode::InvalidArgument);
    // UnresolvedPinType은 "타입 모름·입력 없음" 표시 값이라 두 테이블 모두 InvalidArgument다(개정
    // 39 — 끌기 미리보기 선이 그 색이 되지 않게).
    const editor::GraphPinTypeColor unresolved[] = {{nodegraph::UnresolvedPinType, purple}};
    GraphDomainVisuals unresolvedWire;
    unresolvedWire.domain = env.Intern("UnresolvedWire");
    unresolvedWire.wireTypeColors = unresolved;
    auto rejectedWire = visuals.RegisterDomain(unresolvedWire);
    CHECK(!rejectedWire && rejectedWire.Error() == ErrorCode::InvalidArgument);
    GraphDomainVisuals unresolvedPin;
    unresolvedPin.domain = env.Intern("UnresolvedPin");
    unresolvedPin.unconnectedPinTypeColors = unresolved;
    auto rejectedPin = visuals.RegisterDomain(unresolvedPin);
    CHECK(!rejectedPin && rejectedPin.Error() == ErrorCode::InvalidArgument);
    CHECK(visuals.DomainCount() == 2);

    // 노드 내용 builder: 같은 종류(Add)의 같은 열쇠 A가 연결된 노드(SampleAdd)에서는 Connected
    // 색, 연결 안 된 노드(SampleDefaults — B만 연결)에서는 Unconnected 색이다.
    REQUIRE(visuals.SetPinColor(env.domain, env.typeAdd, env.pinA, blue,
                                editor::GraphPinColorState::Connected));
    REQUIRE(visuals.SetPinColor(env.domain, env.typeAdd, env.pinA, green,
                                editor::GraphPinColorState::Unconnected));
    ContentBench content(env, sample.document, &sample.layout, visuals);
    GraphNodeContent add(env.allocator);
    REQUIRE(content.Build(SampleMain, SampleAdd, GraphPinVisibility::All, add));
    REQUIRE(!add.inputs.IsEmpty());
    REQUIRE(add.inputs[0].key == env.pinA && add.inputs[0].connected);
    CHECK(SameColor(add.inputs[0].color, blue));
    GraphNodeContent defaults(env.allocator);
    REQUIRE(content.Build(SampleMain, SampleDefaults, GraphPinVisibility::All, defaults));
    REQUIRE(!defaults.inputs.IsEmpty());
    REQUIRE(defaults.inputs[0].key == env.pinA && !defaults.inputs[0].connected);
    CHECK(SameColor(defaults.inputs[0].color, green));
}

// 보일 핀: Add는 연결된 A·B, 끝에 빨간 고아 Gone, 연결된 출력 Result다. 비활성 Toggle, 흐름
// 핀(Sequence), 자리 노드(Unknown — 간선 끝 Other, 빨강 제목·오류), 진단 마커.
TEST(GraphView_NodeContentPins) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);

    GraphNodeContent add(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, add));
    CHECK(add.issue == GraphNodeIssue::None);
    CHECK(TextIs(add.title, "Add"));
    CHECK(SameColor(add.titleColor, editor::GraphDefaultNodeTitleColor));
    REQUIRE(add.inputs.Size() == 3);
    CHECK(PinIs(add.inputs[0], env.pinA, true, false));
    CHECK(PinIs(add.inputs[1], env.pinB, true, false));
    CHECK(PinIs(add.inputs[2], env.pinGone, false, true));
    CHECK(SameColor(add.inputs[0].color, FloatColor));
    CHECK(SameColor(add.inputs[2].color, editor::GraphErrorColor));
    CHECK(TextIs(add.inputs[2].name, "Gone"));
    REQUIRE(add.outputs.Size() == 1);
    CHECK(PinIs(add.outputs[0], env.pinResult, true, false));
    CHECK(!add.disabled && !add.marked && !add.advancedArrow);

    GraphNodeContent toggle(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleToggle, GraphPinVisibility::All, toggle));
    CHECK(toggle.disabled);
    // 제목 표시 이름이 없으면 종류 Name 원문이다.
    CHECK(TextIs(toggle.title, "Test.Toggle"));

    // schema가 제목을 정하면 종류 이름보다 먼저다. 실패는 내용 만들기의 실패다.
    env.schema.nodeTitle = "Speed";
    GraphNodeContent titled(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, titled));
    CHECK(TextIs(titled.title, "Speed"));
    env.schema.titleError = ErrorCode::OutOfMemory;
    GraphNodeContent failed(env.allocator);
    auto untitled = bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, failed);
    CHECK(!untitled && untitled.Error() == ErrorCode::OutOfMemory);
    env.schema.titleError = ErrorCode::None;
    env.schema.nodeTitle = StringView();

    GraphNodeContent sequence(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleSequence, GraphPinVisibility::All, sequence));
    REQUIRE(sequence.inputs.Size() == 1);
    REQUIRE(sequence.outputs.Size() == 1);
    CHECK(sequence.inputs[0].kind == PinKind::Flow);
    CHECK(SameColor(sequence.inputs[0].color, editor::GraphFlowPinColor));
    CHECK(PinIs(sequence.outputs[0], env.pinThen, true, false));

    GraphNodeContent unknown(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleUnknown, GraphPinVisibility::All, unknown));
    CHECK(unknown.issue == GraphNodeIssue::UnknownType);
    CHECK(SameColor(unknown.titleColor, editor::GraphErrorColor));
    CHECK(TextIs(unknown.typeText, "Test.Missing"));
    CHECK(unknown.inputs.IsEmpty());
    REQUIRE(unknown.outputs.Size() == 1);
    CHECK(PinIs(unknown.outputs[0], env.pinOther, true, false));
    CHECK(SameColor(unknown.outputs[0].color, editor::GraphDefaultPinColor));

    // 진단 마커는 Info가 아니면 붙고 문구를 쥔다.
    GraphNodeContent marked(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, marked,
                        GraphDiagnosticSeverity::Warning, "Check this"));
    CHECK(marked.marked && marked.markSeverity == GraphDiagnosticSeverity::Warning);
    CHECK(TextIs(marked.markMessage, "Check this"));
    GraphNodeContent info(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, info,
                        GraphDiagnosticSeverity::Info, "Note"));
    CHECK(!info.marked);
}

// 표시 방식: Defaults(Add 종류 — A 기본값만, B 연결, Result 연결 없음). 연결 없는 핀 숨김은 A·
// Result를 숨기고, 기본값 없는 핀 숨김은 A(입력 데이터)를 남긴다. 흐름 핀은 늘 보인다.
TEST(GraphView_NodeContentVisibility) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);

    GraphNodeContent all(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleDefaults, GraphPinVisibility::All, all));
    CHECK(all.inputs.Size() == 2 && all.outputs.Size() == 1);

    GraphNodeContent connected(env.allocator);
    REQUIRE(
        bench.Build(SampleMain, SampleDefaults, GraphPinVisibility::HideNoConnection, connected));
    REQUIRE(connected.inputs.Size() == 1);
    CHECK(PinIs(connected.inputs[0], env.pinB, true, false));
    CHECK(connected.outputs.IsEmpty());

    GraphNodeContent defaults(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleDefaults, GraphPinVisibility::HideNoConnectionNoDefault,
                        defaults));
    REQUIRE(defaults.inputs.Size() == 2);
    CHECK(PinIs(defaults.inputs[0], env.pinA, false, false));
    CHECK(defaults.outputs.IsEmpty());

    // StepB의 출력 Then은 연결이 없어도 흐름 핀이라 보인다.
    GraphNodeContent flow(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleStepB, GraphPinVisibility::HideNoConnection, flow));
    CHECK(flow.inputs.Size() == 1 && flow.outputs.Size() == 1);
    CHECK(!flow.outputs[0].connected);
}

// 고급 핀: 연결 없는 고급 핀은 펼침 전에는 숨고 화살표 줄이 생긴다(방식 "모두"에서만). 펼치거나
// 연결되면 보인다. Hidden 정책 입력은 셋째 방식에서 기본값이 없는 핀이다.
TEST(GraphView_NodeContentAdvanced) {
    TestEnv env;
    REQUIRE(env.ready);
    const Name type = env.Intern("Test.Advanced");
    const Name extra = env.Intern("Extra");
    PinDescriptor advanced = InputPin(extra, TestFloatType, "Extra");
    advanced.advanced = true;
    const PinDescriptor pins[] = {InputPin(env.pinA, TestFloatType, "A"), advanced,
                                  OutputPin(env.pinResult, TestFloatType, "Result")};
    NodeTypeDescriptor descriptor;
    descriptor.type = type;
    descriptor.staticPins = pins;
    REQUIRE(env.Register(descriptor));

    GraphDocument document(env.allocator);
    document.domain = env.domain;
    document.mainGraph = SampleMain;
    Graph main(env.allocator);
    main.id = SampleMain;
    main.role = GraphRole::Main;
    REQUIRE(main.nodes.TryPushBack(MakeNode(env, Id(70), type)));
    REQUIRE(main.nodes.TryPushBack(MakeParam(env, Id(71), 1)));
    REQUIRE(document.graphs.TryPushBack(Move(main)));
    GraphDocumentLayout layout(env.allocator);
    GraphLayout entry(env.allocator);
    entry.graph = SampleMain;
    REQUIRE(entry.nodes.TryPushBack(MakeLayout(env, Id(70), 0, 0)));
    REQUIRE(layout.graphs.TryPushBack(Move(entry)));
    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, document, &layout, visuals.visuals);

    GraphNodeContent folded(env.allocator);
    REQUIRE(bench.Build(SampleMain, Id(70), GraphPinVisibility::All, folded));
    CHECK(folded.inputs.Size() == 1);
    CHECK(folded.advancedArrow && !folded.showAdvanced);
    GraphNodeContent hidden(env.allocator);
    REQUIRE(bench.Build(SampleMain, Id(70), GraphPinVisibility::HideNoConnection, hidden));
    CHECK(!hidden.advancedArrow);

    layout.graphs[0].nodes[0].showAdvanced = true;
    GraphNodeContent shown(env.allocator);
    REQUIRE(bench.Build(SampleMain, Id(70), GraphPinVisibility::All, shown));
    CHECK(shown.inputs.Size() == 2 && shown.advancedArrow && shown.showAdvanced);

    layout.graphs[0].nodes[0].showAdvanced = false;
    REQUIRE(document.graphs[0].edges.TryPushBack(MakeEdge(Id(71), env.pinValue, Id(70), extra)));
    GraphNodeContent linked(env.allocator);
    REQUIRE(bench.Build(SampleMain, Id(70), GraphPinVisibility::All, linked));
    REQUIRE(linked.inputs.Size() == 2);
    CHECK(PinIs(linked.inputs[1], extra, true, false));
}

// 핀 목록 실패: 동적 핀 함수가 실패하는 Dynamic 노드는 PinsFailed와 원인, 빨강 제목이고 핀 줄은
// 간선 끝(Item_1)에서 만든다. 말풍선은 배치에서 온다.
TEST(GraphView_NodeContentPinsFailed) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphNode& dynamic = sample.Node(SampleDynamic);
    REQUIRE(FillRecord(dynamic.properties.bytes, TestDynamicStruct, TestDynamicFailVersion, 0));
    for (GraphLayout& entry : sample.layout.graphs) {
        for (NodeLayout& node : entry.nodes) {
            if (node.node == SampleDynamic) {
                REQUIRE(node.bubble.TryAssign("Hello"));
                node.bubbleVisible = true;
            }
        }
    }

    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);
    GraphNodeContent failed(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleDynamic, GraphPinVisibility::All, failed));
    CHECK(failed.issue == GraphNodeIssue::PinsFailed);
    CHECK(failed.pinsError == ErrorCode::Unsupported);
    CHECK(SameColor(failed.titleColor, editor::GraphErrorColor));
    REQUIRE(failed.inputs.Size() == 1);
    CHECK(PinIs(failed.inputs[0], env.pinItem1, true, false));
    CHECK(failed.bubbleVisible && TextIs(failed.bubble, "Hello"));
}

// 값 정책 Hidden인 입력 핀은 기본값을 두지 않으므로 연결이 없으면 "기본값 없는 핀 숨김"에서 숨는다.
TEST(GraphView_NodeContentHiddenPolicy) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphNode& dynamic = sample.Node(SampleDynamic);
    REQUIRE(FillRecord(dynamic.properties.bytes, TestDynamicStruct, TestDynamicHiddenVersion, 0));
    Array<GraphEdge>& edges = sample.Main().edges;
    for (usize index = 0; index < edges.Size(); ++index) {
        if (edges[index].toNode == SampleDynamic) {
            REQUIRE(edges.TryRemoveAt(index));
            break;
        }
    }

    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);

    GraphNodeContent all(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleDynamic, GraphPinVisibility::All, all));
    CHECK(all.inputs.Size() == 2);

    GraphNodeContent defaults(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleDynamic, GraphPinVisibility::HideNoConnectionNoDefault,
                        defaults));
    REQUIRE(defaults.inputs.Size() == 1);
    CHECK(PinIs(defaults.inputs[0], env.pinItem0, false, false));
}

// 고아 핀은 서술 핀 뒤에 키 순으로 붙고, 같은 키라도 방향이 다르면 고아다(Add 출력 A).
TEST(GraphView_NodeContentOrphanOrder) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphNode& add = sample.Node(SampleAdd);
    RetainedPin alpha(env.allocator);
    alpha.key = env.Intern("Alpha");
    alpha.direction = PinDirection::Input;
    alpha.lastType = TestFloatType;
    RetainedPin output(env.allocator);
    output.key = env.pinA;
    output.direction = PinDirection::Output;
    output.lastType = TestFloatType;
    REQUIRE(add.retainedPins.TryPushBack(Move(alpha)));
    REQUIRE(add.retainedPins.TryPushBack(Move(output)));
    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);

    GraphNodeContent content(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleAdd, GraphPinVisibility::All, content));
    REQUIRE(content.inputs.Size() == 4);
    CHECK(PinIs(content.inputs[0], env.pinA, true, false));
    CHECK(PinIs(content.inputs[1], env.pinB, true, false));
    CHECK(TextIs(content.inputs[2].name, "Alpha"));
    CHECK(content.inputs[2].orphan);
    CHECK(PinIs(content.inputs[3], env.pinGone, false, true));
    REQUIRE(content.outputs.Size() == 2);
    CHECK(PinIs(content.outputs[0], env.pinResult, true, false));
    CHECK(PinIs(content.outputs[1], env.pinA, false, true));
}

// 자리 노드 핀은 보유 핀과 간선 끝을 합쳐 키 순이다(같은 키는 한 줄, 연결은 간선이 있으면 참).
TEST(GraphView_NodeContentPlaceholderPins) {
    TestEnv env;
    REQUIRE(env.ready);
    Sample sample(env);
    REQUIRE(sample.ok);
    GraphNode& unknown = sample.Node(SampleUnknown);
    RetainedPin zeta(env.allocator);
    zeta.key = env.Intern("Zeta");
    zeta.direction = PinDirection::Input;
    zeta.lastType = TestFloatType;
    RetainedPin other(env.allocator);
    other.key = env.pinOther;
    other.direction = PinDirection::Output;
    other.lastType = TestFloatType;
    REQUIRE(unknown.retainedPins.TryPushBack(Move(zeta)));
    REQUIRE(unknown.retainedPins.TryPushBack(Move(other)));
    const Name beta = env.Intern("Beta");
    REQUIRE(
        sample.Main().edges.TryPushBack(MakeEdge(SampleParamB, env.pinValue, SampleUnknown, beta)));
    VisualBench visuals(env);
    REQUIRE(visuals.ok);
    ContentBench bench(env, sample.document, &sample.layout, visuals.visuals);

    GraphNodeContent content(env.allocator);
    REQUIRE(bench.Build(SampleMain, SampleUnknown, GraphPinVisibility::All, content));
    CHECK(content.issue == GraphNodeIssue::UnknownType);
    REQUIRE(content.inputs.Size() == 2);
    CHECK(PinIs(content.inputs[0], beta, true, false));
    CHECK(PinIs(content.inputs[1], env.Intern("Zeta"), false, false));
    REQUIRE(content.outputs.Size() == 1);
    CHECK(PinIs(content.outputs[0], env.pinOther, true, false));
}

} // namespace graph_node_content_tests_file
