#include "../Private/GraphViewIcons.h"
#include "GraphCanvasTestBench.h"
#include "GraphViewTestIconProbe.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeStyle.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintBoxKind.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/VectorImageResolver.h>
#include <UiFramework/Text/TextLabel.h>

// 노드 평면 그리기 시험이다(Docs/Design/NodeGraph 11.4절 NG5b4 GD-V31–35, 11.4.10절 ME0):
// 그라데이션·흐린 그림자 없음(선택 노드·노드 층 포함, 그림자 크기를 주면 노드 층이 그린다), 테두리
// 상자(비활성은 테두리 알파 × disabledBodyAlpha), 제목 칸 단색 바탕과 도메인 색 띠, 데이터 핀만
// 있는 노드는 삼각형 기록 없음(원 옆 화살표 없음), 핀 그림 아이콘(연결 여부 키·그림 상자·핀 색 —
// ME0b), 두 열 바탕과 구분선, 맨 아래 오류 줄·비활성 띠의 아래 모서리 반경, 경고 줄 색·글자색·앞
// 아이콘, 말풍선 테두리.

using namespace rocks;

namespace graph_node_paint_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphNodeElement;
using editor::GraphNodeStyle;
using editor::test::CanvasBench;
using IconProbe = editor::test::GraphViewTestIconProbe;

namespace {

constexpr float Tolerance = 1e-4f;

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool SameColor(const LinearColor& a, const LinearColor& b) noexcept {
    return Near(a.r, b.r) && Near(a.g, b.g) && Near(a.b, b.b) && Near(a.a, b.a);
}

bool Paint(const GraphNodeElement& element, ui::PaintList& list) noexcept {
    list.Clear();
    return static_cast<bool>(element.OnPaint(list, 0));
}

// 그리기 기록 상자의 노드 로컬 왼쪽 위다(노드 배치 변환의 역).
bool LocalOrigin(const GraphNodeElement& element, const ui::PaintBox& box, Vec2& out) noexcept {
    ui::AffineTransform2D inverse;
    if (!element.GetGeometry().layout.TryInverse(inverse)) {
        return false;
    }

    out = inverse.Apply(box.geometry.layout.Apply(Vec2{0, 0}));
    return true;
}

// 노드 오류 줄 글자 레이블이다(노드의 자식은 모두 MakeLabel이 만든 TextLabel — 글자로 찾는다).
const ui::TextLabel* FindLabel(const GraphNodeElement& element, StringView text) noexcept {
    for (usize index = 0; index < element.ChildCount(); ++index) {
        const auto* label = static_cast<const ui::TextLabel*>(element.ChildAt(index));
        if (label != nullptr && label->GetText() == text) {
            return label;
        }
    }

    return nullptr;
}

// 노드 전체 모양(네 모서리 radius)에서 잘라 칠한 영역 기록이 있는지다(본문 영역 칠하기 — 기록
// 상자는 region 자리·크기이고 둥근 모양 크기는 노드 크기다).
bool HasRegion(const GraphNodeElement& element, const ui::PaintList& list,
               const Box2<float>& region, const LinearColor& color, float radius) noexcept {
    const Vec2 size = element.Layout().size;
    for (const ui::PaintBox& box : list.Boxes()) {
        Vec2 origin;
        if (!box.roundedBox || !SameColor(box.color, color) || !LocalOrigin(element, box, origin)) {
            continue;
        }

        if (Near(box.roundedSize.x, size.x) && Near(box.roundedSize.y, size.y) &&
            Near(box.cornerRadius.x, radius) && Near(box.cornerRadius.z, radius) &&
            Near(origin.x, region.min.x) && Near(origin.y, region.min.y) &&
            Near(box.geometry.size.x, region.Size().x) &&
            Near(box.geometry.size.y, region.Size().y)) {
            return true;
        }
    }

    return false;
}

LinearColor Faded(LinearColor color, float scale) noexcept {
    color.a *= scale;
    return color;
}

// ParamA에 경고, Add에 오류 표지를 건다.
bool SetSampleIssues(CanvasBench& bench) noexcept {
    Allocator& allocator = bench.env.allocator;
    const auto make = [&](Guid node, GraphDiagnosticSeverity severity) noexcept {
        GraphDiagnostic diagnostic(allocator);
        diagnostic.graph = SampleMain;
        diagnostic.node = node;
        diagnostic.severity = severity;
        (void)diagnostic.message.TryAssign("Check");
        return diagnostic;
    };
    Array<GraphDiagnostic> diagnostics(allocator);
    return diagnostics.TryPushBack(make(SampleParamA, GraphDiagnosticSeverity::Warning)) &&
           diagnostics.TryPushBack(make(SampleAdd, GraphDiagnosticSeverity::Error)) &&
           static_cast<bool>(bench.canvas->SetDiagnostics(diagnostics.View())) && bench.Paint();
}

} // namespace

TEST(GraphView_NodePaintFlat) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    CHECK(style.shadowSize == 0.0f);

    // 선택 노드도 그림자가 없다(외곽선만).
    const Guid selected[] = {SampleAdd};
    canvas.SetSelection(selected);
    REQUIRE(bench.Paint());

    ui::PaintList list(bench.env.allocator);
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const GraphNodeElement* element = canvas.NodeElementAt(index);
        REQUIRE(element != nullptr);
        if (element->Content().reroute) {
            // 재경유 점은 본문이 없다(GraphCanvasRerouteTests가 본다).
            continue;
        }

        REQUIRE(Paint(*element, list));
        // 비활성 노드 테두리는 본문처럼 알파 ×disabledBodyAlpha다.
        LinearColor border = style.bodyBorderColor;
        if (element->Content().disabled) {
            border.a *= style.disabledBodyAlpha;
        }

        bool bordered = false;
        for (const ui::PaintBox& box : list.Boxes()) {
            CHECK(box.gradientAxis == ui::GradientAxis::None);
            CHECK(!(box.shadowSigma > 0.0f));
            if (box.roundedBox && Near(box.outlineWidth, style.bodyBorderWidth) &&
                SameColor(box.outlineColor, border)) {
                bordered = true;
            }
        }

        CHECK(bordered);
    }

    // 데이터 핀만 있는 노드(Add)는 삼각형 기록이 없다(원 옆 화살표 없음). 제목 칸은 단색 바탕이다
    // (MEG3 — 노드 모양의 제목 영역 조각).
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    REQUIRE(Paint(*add, list));
    usize meshes = 0;
    const float radius = style.bodyCornerRadius;
    for (const ui::PaintBox& box : list.Boxes()) {
        meshes += box.kind == ui::PaintBoxKind::Mesh ? 1 : 0;
    }

    CHECK(meshes == 0);
    CHECK(HasRegion(*add, list, add->Layout().title, style.titleBackgroundColor, radius));

    // 알 수 없는 종류 노드는 맨 아래 오류 줄이고 아래 모서리만 둥글다.
    const GraphNodeElement* unknown = canvas.FindNodeElement(SampleUnknown);
    REQUIRE(unknown != nullptr);
    REQUIRE(unknown->Layout().hasError);
    REQUIRE(!unknown->Layout().hasAdvancedArrow);
    REQUIRE(Paint(*unknown, list));
    bool errorRow = false;
    for (const ui::PaintBox& box : list.Boxes()) {
        if (SameColor(box.color, style.errorRowColor)) {
            errorRow = Near(box.cornerRadius.x, 0.0f) && Near(box.cornerRadius.y, 0.0f) &&
                       Near(box.cornerRadius.z, radius) && Near(box.cornerRadius.w, radius);
        }
    }

    CHECK(errorRow);
}

// 비활성 노드(Toggle): 테두리 알파는 style 테두리 알파와 상관없이 한 번만 × disabledBodyAlpha고,
// 맨 아래 줄인 비활성 띠는 아래 모서리가 (반경 − 띠 좌우 여백)으로 둥글다.
TEST(GraphView_NodePaintDisabled) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    GraphNodeStyle style = canvas.NodeStyle();
    style.bodyBorderColor.a = 0.8f;
    canvas.SetNodeStyle(style);
    REQUIRE(bench.Paint());

    const GraphNodeElement* toggle = canvas.FindNodeElement(SampleToggle);
    REQUIRE(toggle != nullptr);
    REQUIRE(toggle->Content().disabled);
    REQUIRE(toggle->Layout().hasBanner);
    REQUIRE(!toggle->Layout().hasError && !toggle->Layout().hasAdvancedArrow);
    ui::PaintList list(bench.env.allocator);
    REQUIRE(Paint(*toggle, list));
    LinearColor border = style.bodyBorderColor;
    border.a = 0.8f * style.disabledBodyAlpha;
    const float bannerRadius =
        math::Max(style.bodyCornerRadius - style.bannerHorizontalPadding, 0.0f);
    bool bordered = false;
    bool banner = false;
    for (const ui::PaintBox& box : list.Boxes()) {
        if (box.roundedBox && Near(box.outlineWidth, style.bodyBorderWidth) &&
            SameColor(box.outlineColor, border)) {
            bordered = true;
        }

        if (SameColor(box.color, style.disabledBannerColor)) {
            banner = Near(box.cornerRadius.x, 0.0f) && Near(box.cornerRadius.y, 0.0f) &&
                     Near(box.cornerRadius.z, bannerRadius) &&
                     Near(box.cornerRadius.w, bannerRadius);
        }
    }

    CHECK(bordered);
    CHECK(banner);
}

// 핀 그림은 핀마다 아이콘 하나다(11.4.10절 ME0b): 연결 여부에 맞는 키(데이터 고리·고리 + 점, 흐름
// 외곽선·채움), 그림 상자와 같은 자리·크기(데이터 고리가 상자에 꼭 맞아 연결선 끝점이 고리
// 가장자리다), 핀 색(비활성 노드는 disabledPinIconAlpha). 주 그래프 모든 노드를 본다(연결된 핀·열린
// 핀·비활성 노드가 다 있다).
TEST(GraphView_NodePaintPinIcons) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    ui::PaintList list(bench.env.allocator);
    IconProbe probe;
    list.SetVectorImageResolver(&probe);
    bool sawConnected = false;
    bool sawOpen = false;
    bool sawFlowConnected = false;
    bool sawFlowOpen = false;
    bool sawDisabled = false;
    for (usize node = 0; node < canvas.NodeElementCount(); ++node) {
        const GraphNodeElement* element = canvas.NodeElementAt(node);
        REQUIRE(element != nullptr);
        if (element->Content().reroute) {
            // 재경유 점은 두 핀이 한 그림이다(GraphCanvasRerouteTests가 본다).
            continue;
        }

        REQUIRE(Paint(*element, list));
        const editor::GraphNodeContent& content = element->Content();
        sawDisabled = sawDisabled || content.disabled;
        const auto check = [&](const editor::GraphPinRowLayout& row,
                               const editor::GraphNodePinContent& pin) noexcept {
            const bool flow = pin.kind == PinKind::Flow;
            sawConnected = sawConnected || (!flow && pin.connected);
            sawOpen = sawOpen || (!flow && !pin.connected);
            sawFlowConnected = sawFlowConnected || (flow && pin.connected);
            sawFlowOpen = sawFlowOpen || (flow && !pin.connected);
            // 연결선 끝점은 그림 상자의 바깥 가장자리(입력 왼쪽·출력 오른쪽) 세로 가운데다.
            const bool input = pin.direction == PinDirection::Input;
            CHECK(Near(row.endpoint.x, input ? row.icon.min.x : row.icon.max.x));
            CHECK(Near(row.endpoint.y, row.icon.Center().y));
            const ui::VectorImageKey key =
                flow ? (pin.connected ? editor::graph_icons::PinFlowConnected
                                      : editor::graph_icons::PinFlow)
                     : (pin.connected ? editor::graph_icons::PinDataConnected
                                      : editor::graph_icons::PinData);
            const Vec2 expectedSize = flow ? style.flowPinIconSize : style.dataPinIconSize;
            CHECK(Near(row.icon.Size().x, expectedSize.x));
            CHECK(Near(row.icon.Size().y, expectedSize.y));
            LinearColor color = pin.color;
            if (content.disabled) {
                color.a *= style.disabledPinIconAlpha;
            }

            // 그 자리의 그림 기록은 아이콘 하나뿐이다(도형 고리·점이 함께 남지 않는다).
            usize icons = 0;
            usize others = 0;
            for (const ui::PaintBox& box : list.Boxes()) {
                Vec2 origin;
                REQUIRE(LocalOrigin(*element, box, origin));
                if (!Near(origin.x, row.icon.min.x) || !Near(origin.y, row.icon.min.y) ||
                    !Near(box.geometry.size.x, row.icon.Size().x) ||
                    !Near(box.geometry.size.y, row.icon.Size().y)) {
                    continue;
                }

                if (box.resource == IconProbe::ResourceOf(key) && SameColor(box.color, color)) {
                    ++icons;
                } else {
                    ++others;
                }
            }

            CHECK(icons == 1);
            CHECK(others == 0);
        };
        const editor::GraphNodeLayout& layout = element->Layout();
        for (usize index = 0; index < layout.inputs.Size() && index < content.inputs.Size();
             ++index) {
            check(layout.inputs[index], content.inputs[index]);
        }

        for (usize index = 0; index < layout.outputs.Size() && index < content.outputs.Size();
             ++index) {
            check(layout.outputs[index], content.outputs[index]);
        }
    }

    CHECK(sawConnected);
    CHECK(sawOpen);
    CHECK(sawFlowConnected);
    CHECK(sawFlowOpen);
    CHECK(sawDisabled);
}

// 두 열 바탕(MEG2): 노드 모양을 겹치지 않는 영역으로 잘라 칠한다 — 핀 영역의 입력 열(bodyColor,
// 왼쪽부터 열 경계까지 — 남는 폭은 입력 열)과 출력 열(outputColumnColor, 경계부터 오른쪽 끝까지 —
// 출력 줄 slot 최대 폭). 구분선은 경계 가운데에 두께만큼이다. 한 열 노드는 그 열 바탕 하나이고
// 구분선이 없다. 비활성 노드는 모든 영역이 같은 알파 배율이다.
TEST(GraphView_NodePaintColumns) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    const float radius = style.bodyCornerRadius;
    ui::PaintList list(bench.env.allocator);

    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    const editor::GraphNodeLayout& layout = add->Layout();
    const Vec2 size = layout.size;
    const Box2<float>& pins = layout.pinArea;
    REQUIRE(layout.columnSplit > 0.0f && layout.columnSplit < size.x);
    REQUIRE(pins.max.y > pins.min.y);
    float outputWidth = 0.0f;
    for (const editor::GraphPinRowLayout& row : layout.outputs) {
        outputWidth = math::Max(outputWidth, row.slot.Size().x);
    }

    CHECK(Near(layout.columnSplit, size.x - outputWidth));
    REQUIRE(Paint(*add, list));
    const float split = layout.columnSplit;
    CHECK(HasRegion(*add, list, Box2<float>({0.0f, pins.min.y}, {split, pins.max.y}),
                    style.bodyColor, radius));
    CHECK(HasRegion(*add, list, Box2<float>({split, pins.min.y}, {size.x, pins.max.y}),
                    style.outputColumnColor, radius));
    const float half = style.columnDividerWidth * 0.5f;
    CHECK(HasRegion(*add, list, Box2<float>({split - half, pins.min.y}, {split + half, pins.max.y}),
                    style.columnDividerColor, radius));
    // 영역끼리 겹치지 않는다: 노드 전체 크기 본문 상자가 없다.
    CHECK(!HasRegion(*add, list, Box2<float>({0.0f, 0.0f}, size), style.bodyColor, radius));

    // 출력만 있는 노드(ParamA)는 출력 열 바탕 하나이고 구분선이 없다.
    const GraphNodeElement* param = canvas.FindNodeElement(SampleParamA);
    REQUIRE(param != nullptr);
    const editor::GraphNodeLayout& paramLayout = param->Layout();
    REQUIRE(paramLayout.inputs.IsEmpty() && !paramLayout.outputs.IsEmpty());
    CHECK(Near(paramLayout.columnSplit, 0.0f));
    REQUIRE(Paint(*param, list));
    const Box2<float>& paramPins = paramLayout.pinArea;
    CHECK(HasRegion(*param, list,
                    Box2<float>({0.0f, paramPins.min.y}, {paramLayout.size.x, paramPins.max.y}),
                    style.outputColumnColor, radius));
    // 열 구분선(핀 영역 높이)이 없다(제목 구분선은 같은 색일 수 있어 높이로 가른다).
    for (const ui::PaintBox& box : list.Boxes()) {
        CHECK(!(SameColor(box.color, style.columnDividerColor) &&
                Near(box.geometry.size.y, paramPins.Size().y)));
    }

    // 비활성 노드(Toggle)는 제목 칸·열 바탕이 모두 disabledBodyAlpha 배율이다.
    const GraphNodeElement* toggle = canvas.FindNodeElement(SampleToggle);
    REQUIRE(toggle != nullptr);
    REQUIRE(toggle->Content().disabled);
    const editor::GraphNodeLayout& toggleLayout = toggle->Layout();
    REQUIRE(Paint(*toggle, list));
    const float alpha = style.disabledBodyAlpha;
    CHECK(HasRegion(*toggle, list, toggleLayout.title, Faded(style.titleBackgroundColor, alpha),
                    radius));
    const Box2<float>& togglePins = toggleLayout.pinArea;
    const float toggleSplit = toggleLayout.columnSplit;
    if (toggleSplit > 0.0f) {
        CHECK(HasRegion(*toggle, list,
                        Box2<float>({0.0f, togglePins.min.y}, {toggleSplit, togglePins.max.y}),
                        Faded(style.bodyColor, alpha), radius));
    }

    if (toggleSplit < toggleLayout.size.x) {
        CHECK(HasRegion(
            *toggle, list,
            Box2<float>({toggleSplit, togglePins.min.y}, {toggleLayout.size.x, togglePins.max.y}),
            Faded(style.outputColumnColor, alpha), radius));
    }
}

// 제목 칸(MEG3): 위 가장자리 도메인 제목색 띠(노드 모양 조각이라 위 모서리 곡선을 따른다)와 아래
// 구분선이다. LowestDetail에서도 칸·띠·구분선을 그리고 제목 글자만 숨긴다. 띠·구분선은 화면에서
// 최소 1 장치 픽셀이다(축소 화면에서 픽셀 중심을 못 덮어 사라지지 않게).
TEST(GraphView_NodePaintTitleStripe) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    const float radius = style.bodyCornerRadius;
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    const Box2<float> title = add->Layout().title;
    ui::PaintList list(bench.env.allocator);

    // 지금 화면 배율에서 1 장치 픽셀의 노드 로컬 길이다.
    const auto onePixel = [&]() noexcept {
        const ui::AffineTransform2D& render = add->GetGeometry().render;
        return 1.0f / math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
    };

    // 제목 글자 레이블이다(노드 로컬 왼쪽 위가 titleText 자리인 자식).
    const auto titleLabel = [&]() noexcept -> const ui::Element* {
        ui::AffineTransform2D inverse;
        if (!add->GetGeometry().layout.TryInverse(inverse)) {
            return nullptr;
        }

        const Box2<float>& text = add->Layout().titleText;
        for (usize index = 0; index < add->ChildCount(); ++index) {
            const ui::Element* child = add->ChildAt(index);
            if (child == nullptr) {
                continue;
            }

            const Vec2 origin = inverse.Apply(child->GetGeometry().layout.Apply(Vec2{0, 0}));
            if (Near(origin.x, text.min.x) && Near(origin.y, text.min.y)) {
                return child;
            }
        }

        return nullptr;
    };
    const auto paintsTitle = [&](float stripeHeight, float dividerWidth) noexcept {
        const Box2<float> stripe(title.min, {title.max.x, title.min.y + stripeHeight});
        const Box2<float> divider({title.min.x, title.max.y - dividerWidth}, title.max);
        return Paint(*add, list) &&
               HasRegion(*add, list, title, style.titleBackgroundColor, radius) &&
               HasRegion(*add, list, stripe, add->Content().titleColor, radius) &&
               HasRegion(*add, list, divider, style.titleDividerColor, radius);
    };

    // 띠는 테두리보다 나중에 그린다(테두리가 띠의 첫 픽셀을 덮지 않게).
    REQUIRE(Paint(*add, list));
    usize borderIndex = list.Boxes().Size();
    usize stripeIndex = 0;
    for (usize index = 0; index < list.Boxes().Size(); ++index) {
        const ui::PaintBox& box = list.Boxes()[index];
        if (box.roundedBox && Near(box.outlineWidth, style.bodyBorderWidth) &&
            Near(box.geometry.size.x, add->Layout().size.x) &&
            Near(box.geometry.size.y, add->Layout().size.y)) {
            borderIndex = index;
        }

        if (SameColor(box.color, add->Content().titleColor) &&
            Near(box.geometry.size.y, style.titleStripeHeight)) {
            stripeIndex = index;
        }
    }

    CHECK(borderIndex < stripeIndex);

    // 1:1에서는 스타일 두께 그대로다.
    CHECK(add->Detail() != editor::GraphDetail::Lowest);
    REQUIRE(style.titleStripeHeight >= onePixel());
    REQUIRE(style.titleDividerWidth >= onePixel());
    CHECK(paintsTitle(style.titleStripeHeight, style.titleDividerWidth));
    const ui::Element* label = titleLabel();
    REQUIRE(label != nullptr);
    CHECK(label->GetVisibility() != ui::Visibility::Hidden);

    // 축소하면 두께는 장치 픽셀의 정수배다(노드마다 1픽셀과 2픽셀로 갈리지 않는다).
    editor::GraphViewTransform smaller = canvas.View();
    REQUIRE(smaller.zoomLevel >= 2);
    smaller.zoomLevel -= 2;
    canvas.SetView(smaller);
    REQUIRE(bench.Paint());
    REQUIRE(add->Detail() != editor::GraphDetail::Lowest);
    const float smallPixel = onePixel();
    const auto wholePixels = [smallPixel](float thickness) noexcept {
        return math::Max(1.0f, math::Round(thickness / smallPixel)) * smallPixel;
    };
    CHECK(!Near(wholePixels(style.titleStripeHeight), style.titleStripeHeight));
    CHECK(paintsTitle(wholePixels(style.titleStripeHeight), wholePixels(style.titleDividerWidth)));

    // 가장 작은 확대 단계는 LowestDetail이다.
    editor::GraphViewTransform lowest = canvas.View();
    lowest.zoomLevel = 0;
    canvas.SetView(lowest);
    REQUIRE(bench.Paint());
    REQUIRE(add->Detail() == editor::GraphDetail::Lowest);
    // 배율 0.1에서 스타일 두께(2·1)는 1 장치 픽셀보다 얇다 — 1 장치 픽셀로 늘어난다.
    const float pixel = onePixel();
    REQUIRE(style.titleStripeHeight < pixel);
    REQUIRE(style.titleDividerWidth < pixel);
    CHECK(paintsTitle(pixel, pixel));
    CHECK(label->GetVisibility() == ui::Visibility::Hidden);
}

// 경고 표지는 노랑 줄·어두운 글자, 오류 표지는 빨강 줄·흰 글자다. 말풍선은 테두리 있는 둥근
// 상자다.
TEST(GraphView_NodePaintIssueRowsAndBubble) {
    CanvasBench bench;
    for (auto& entry : bench.sample.layout.graphs) {
        for (auto& node : entry.nodes) {
            if (node.node == SampleParamB) {
                REQUIRE(node.bubble.TryAssign("Hello"));
                node.bubbleVisible = true;
            }
        }
    }

    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    Allocator& allocator = bench.env.allocator;
    REQUIRE(SetSampleIssues(bench));

    const GraphNodeElement* warned = canvas.FindNodeElement(SampleParamA);
    const GraphNodeElement* failed = canvas.FindNodeElement(SampleAdd);
    REQUIRE(warned != nullptr && failed != nullptr);
    const ui::TextLabel* warning = FindLabel(*warned, "WARNING!");
    const ui::TextLabel* error = FindLabel(*failed, "ERROR!");
    REQUIRE(warning != nullptr && error != nullptr);
    CHECK(SameColor(warning->GetColor().value, style.warningTextColor));
    CHECK(SameColor(error->GetColor().value, style.errorTextColor));

    ui::PaintList list(allocator);
    const auto hasRow = [&](const GraphNodeElement& element, const LinearColor& color) noexcept {
        if (!Paint(element, list)) {
            return false;
        }

        for (const ui::PaintBox& box : list.Boxes()) {
            if (SameColor(box.color, color)) {
                return true;
            }
        }

        return false;
    };
    CHECK(hasRow(*warned, style.warningRowColor));
    CHECK(!hasRow(*warned, style.errorRowColor));
    CHECK(hasRow(*failed, style.errorRowColor));

    const GraphNodeElement* bubbled = canvas.FindNodeElement(SampleParamB);
    REQUIRE(bubbled != nullptr);
    REQUIRE(bubbled->PaintOverhang().top > 0.0f);
    REQUIRE(Paint(*bubbled, list));
    bool bubble = false;
    for (const ui::PaintBox& box : list.Boxes()) {
        if (box.roundedBox && SameColor(box.color, style.bubbleColor) &&
            Near(box.outlineWidth, style.bubbleBorderWidth) &&
            SameColor(box.outlineColor, style.bubbleBorderColor)) {
            bubble = true;
        }
    }

    CHECK(bubble);
}

// 표지 줄(MEG8): 높이는 issueRowHeight이고, 줄 왼쪽 여백 뒤에 issueIconSize 정사각 공용 알림
// 아이콘(경고 Warning·오류 Error)을 줄 글자색으로 칠해 줄 세로 가운데에 둔다. 글자는 아이콘 +
// pinLabelGap 뒤, 줄 세로 가운데다.
TEST(GraphView_NodePaintIssueIcon) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    REQUIRE(SetSampleIssues(bench));
    const GraphNodeElement* warned = canvas.FindNodeElement(SampleParamA);
    const GraphNodeElement* failed = canvas.FindNodeElement(SampleAdd);
    REQUIRE(warned != nullptr && failed != nullptr);
    ui::PaintList list(bench.env.allocator);
    IconProbe probe;
    list.SetVectorImageResolver(&probe);
    const float icon = style.issueIconSize;
    const auto check = [&](const GraphNodeElement& element, StringView text, ui::VectorImageKey key,
                           const LinearColor& color) noexcept {
        REQUIRE(element.Layout().hasError);
        const Box2<float>& row = element.Layout().error;
        CHECK(Near(row.Size().y, style.issueRowHeight));
        REQUIRE(Paint(element, list));
        CHECK(probe.lastKey == key);
        bool found = false;
        for (const ui::PaintBox& box : list.Boxes()) {
            Vec2 origin;
            REQUIRE(LocalOrigin(element, box, origin));
            if (Near(box.geometry.size.x, icon) && Near(box.geometry.size.y, icon) &&
                Near(origin.x, row.min.x + style.issuePadding.left) &&
                Near(origin.y + icon * 0.5f, row.Center().y) && SameColor(box.color, color)) {
                found = true;
            }
        }

        CHECK(found);
        const ui::TextLabel* label = FindLabel(element, text);
        REQUIRE(label != nullptr);
        ui::AffineTransform2D inverse;
        REQUIRE(element.GetGeometry().layout.TryInverse(inverse));
        const Vec2 labelOrigin = inverse.Apply(label->GetGeometry().layout.Apply(Vec2{0, 0}));
        CHECK(Near(labelOrigin.x, row.min.x + style.issuePadding.left + icon + style.pinLabelGap));
        CHECK(Near(labelOrigin.y + label->GetDesiredSize().y * 0.5f, row.Center().y));
    };
    check(*warned, "WARNING!", ui::icons::Warning, style.warningTextColor);
    check(*failed, "ERROR!", ui::icons::Error, style.errorTextColor);
}

// 노드 층은 기본(그림자 크기 0)이면 흐린 그림자를 하나도 그리지 않고, 크기를 주면 그린다.
TEST(GraphView_NodePaintLayerShadow) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    const auto shadows = [&bench]() noexcept -> usize {
        ui::PaintList list(bench.env.allocator);
        if (!bench.app.BuildPaintList(ui::Geometry::Root(editor::test::CanvasViewport, {}), 1,
                                      list)) {
            return usize(-1);
        }

        usize count = 0;
        for (const ui::PaintBox& box : list.Boxes()) {
            count += box.shadowSigma > 0.0f ? 1 : 0;
        }

        return count;
    };
    CHECK(shadows() == 0);

    GraphNodeStyle style = bench.canvas->NodeStyle();
    style.shadowSize = 12.0f;
    bench.canvas->SetNodeStyle(style);
    REQUIRE(bench.Paint());
    const usize count = shadows();
    CHECK(count != usize(-1) && count > 0);
}

} // namespace graph_node_paint_tests_file
