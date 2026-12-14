#include "GraphCanvasTestBench.h"

#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeStyle.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintBoxKind.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/TextLabel.h>

// 노드 평면 그리기 시험이다(Docs/Design/NodeGraph 11.4절 NG5b4 GD-V31–35): 그라데이션·흐린 그림자
// 없음(선택 노드·노드 층 포함, 그림자 크기를 주면 노드 층이 그린다), 테두리 상자(비활성은 테두리
// 알파 × disabledBodyAlpha), 제목 칸 단색(제목색 × 배율), 데이터 핀만 있는 노드는 삼각형 기록
// 없음(원 옆 화살표 없음), 원은 연결선 끝점 쪽 가장자리, 맨 아래 오류 줄·비활성 띠의 아래 모서리
// 반경, 경고 줄 색·글자색, 말풍선 테두리.

using namespace rocks;

namespace graph_node_paint_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphNodeElement;
using editor::GraphNodeStyle;
using editor::test::CanvasBench;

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

    // 데이터 핀만 있는 노드(Add)는 삼각형 기록이 없다(원 옆 화살표 없음). 제목 칸은 제목색 × 배율
    // 단색이다.
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    REQUIRE(Paint(*add, list));
    usize meshes = 0;
    bool titled = false;
    const LinearColor title = add->Content().titleColor;
    const float scale = style.titleColorScale;
    const LinearColor flatTitle{title.r * scale, title.g * scale, title.b * scale, title.a};
    const float radius = style.bodyCornerRadius;
    for (const ui::PaintBox& box : list.Boxes()) {
        meshes += box.kind == ui::PaintBoxKind::Mesh ? 1 : 0;
        if (Near(box.cornerRadius.x, radius) && Near(box.cornerRadius.z, 0.0f) &&
            SameColor(box.color, flatTitle)) {
            titled = true;
        }
    }

    CHECK(meshes == 0);
    CHECK(titled);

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

// 데이터 핀 원은 연결선 끝점 쪽 가장자리에 붙는다(입력은 그림 상자 왼쪽, 출력은 오른쪽).
TEST(GraphView_NodePaintPinCircles) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    editor::GraphCanvas& canvas = *bench.canvas;
    const GraphNodeStyle& style = canvas.NodeStyle();
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    ui::PaintList list(bench.env.allocator);
    REQUIRE(Paint(*add, list));

    // 원(가로세로 같은 둥근 상자, 반경 = 지름 / 2)의 노드 로컬 왼쪽 위 목록이다.
    Array<Vec2> circles(bench.env.allocator);
    float diameter = 0.0f;
    for (const ui::PaintBox& box : list.Boxes()) {
        const Vec2 size = box.roundedSize;
        if (box.roundedBox && size.x > 0.0f && Near(size.x, size.y) &&
            Near(box.cornerRadius.x, size.x * 0.5f)) {
            Vec2 origin;
            REQUIRE(LocalOrigin(*add, box, origin));
            REQUIRE(circles.TryPushBack(origin));
            diameter = size.x;
        }
    }

    REQUIRE(Near(diameter, style.dataPinDiameter));
    const auto found = [&](float left, float middle) noexcept {
        for (const Vec2& circle : circles) {
            if (Near(circle.x, left) && Near(circle.y + diameter * 0.5f, middle)) {
                return true;
            }
        }

        return false;
    };
    REQUIRE(add->Layout().inputs.Size() > 0 && add->Layout().outputs.Size() > 0);
    for (const auto& row : add->Layout().inputs) {
        CHECK(found(row.icon.min.x, row.icon.Center().y));
    }

    for (const auto& row : add->Layout().outputs) {
        CHECK(found(row.icon.max.x - diameter, row.icon.Center().y));
    }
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
    const auto make = [&](Guid node, GraphDiagnosticSeverity severity) noexcept {
        GraphDiagnostic diagnostic(allocator);
        diagnostic.graph = SampleMain;
        diagnostic.node = node;
        diagnostic.severity = severity;
        (void)diagnostic.message.TryAssign("Check");
        return diagnostic;
    };
    Array<GraphDiagnostic> diagnostics(allocator);
    REQUIRE(diagnostics.TryPushBack(make(SampleParamA, GraphDiagnosticSeverity::Warning)));
    REQUIRE(diagnostics.TryPushBack(make(SampleAdd, GraphDiagnosticSeverity::Error)));
    REQUIRE(canvas.SetDiagnostics(diagnostics.View()));
    REQUIRE(bench.Paint());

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
    REQUIRE(bubbled->TopOverhang() > 0.0f);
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
