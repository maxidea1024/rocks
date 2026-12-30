#include "../Private/GraphGalleryPage.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestIconProbe.h"
#include "GraphViewTestLogs.h"
#include "GraphViewTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphActionMenu.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintBoxKind.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>

// 갤러리 "Node Graph" 쪽 시험이다(Docs/Design/NodeGraph 11.4절 NG5b3 — 창 없이): 셰이퍼 없으면
// NotReady와 Error 로그 하나, 쪽이 표본을 세워 캔버스에 붙이고 자가 검사(캡처 없이)가 노드·연결선
// 수를 맞추며, 표본이 담기로 한 모양(비활성·자리 노드·고아 핀·고급 화살표·말풍선·진단 둘)이 노드
// 내용에 있고, 쪽을 부수면 캔버스가 모델을 놓는다.

using namespace rocks;

namespace graph_gallery_page_tests_file {

using editor::GraphActionMenu;
using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphNodeContent;
using editor::GraphNodeElement;
using editor::GraphNodeIssue;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestIconProbe;
using editor::test::GraphViewTestLogs;
using editor::test::GraphViewTestShaper;

namespace {

// 표본 노드·간선 수다(GraphGallerySample — 계산 줄·흐름 줄·자리 노드).
constexpr usize GalleryNodeCount = 9;
constexpr usize GalleryEdgeCount = 9;
// 도메인 항목 시험의 창 크기다(400 × 400 메뉴가 들어간다).
constexpr Vec2 GalleryMenuViewport{1000, 700};

// 셰이퍼 없음 Error 로그 문구다(GraphGalleryPage::Initialize).
constexpr const char* NeedsShaperTemplate =
    "The node graph gallery page needs the shell text shaper";

// 캔버스 노드 가운데 조건에 맞는 첫 노드 내용이다.
template <class Predicate>
const GraphNodeContent* FindContent(const GraphCanvas& canvas, Predicate predicate) noexcept {
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const GraphNodeElement* node = canvas.NodeElementAt(index);
        if (node != nullptr && predicate(node->Content())) {
            return &node->Content();
        }
    }

    return nullptr;
}

// 색 비교 허용 오차다.
constexpr float ArrowTolerance = 1e-4f;

bool ArrowNear(float a, float b) noexcept {
    return math::Abs(a - b) <= ArrowTolerance;
}

// 노드를 그려 고급 핀 화살표 아이콘(key)이 화살표 줄 가운데 advancedArrowIconSize 상자에 color로
// 몇 번 칠해졌는지 센다. 삼각형 기록(Mesh)이 있으면 meshFree가 거짓이다.
usize CountArrowIcons(const GraphNodeElement& node, const editor::GraphNodeStyle& style,
                      ui::VectorImageKey key, LinearColor color, Allocator& allocator,
                      bool& meshFree) noexcept {
    ui::PaintList list(allocator);
    GraphViewTestIconProbe probe;
    list.SetVectorImageResolver(&probe);
    meshFree = true;
    ui::AffineTransform2D inverse;
    if (!node.OnPaint(list, 0) || !node.GetGeometry().layout.TryInverse(inverse)) {
        return 0;
    }

    const float size = style.advancedArrowIconSize;
    const Vec2 expected = node.Layout().advancedArrow.Center() - Vec2{size, size} * 0.5f;
    usize arrows = 0;
    for (const ui::PaintBox& box : list.Boxes()) {
        meshFree = meshFree && box.kind != ui::PaintBoxKind::Mesh;
        if (box.resource != GraphViewTestIconProbe::ResourceOf(key)) {
            continue;
        }

        const Vec2 origin = inverse.Apply(box.geometry.layout.Apply(Vec2{0, 0}));
        if (ArrowNear(origin.x, expected.x) && ArrowNear(origin.y, expected.y) &&
            ArrowNear(box.geometry.size.x, size) && ArrowNear(box.geometry.size.y, size) &&
            ArrowNear(box.color.r, color.r) && ArrowNear(box.color.g, color.g) &&
            ArrowNear(box.color.b, color.b) && ArrowNear(box.color.a, color.a)) {
            ++arrows;
        }
    }

    return arrows;
}

} // namespace

TEST(GraphView_GalleryPageNeedsShaper) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    auto page = SharedPtr<GraphGalleryPage>::TryMake(allocator, allocator,
                                                     SharedPtr<ui::TextShaper>(), ModuleLease());
    REQUIRE(page);
    CHECK(page.Value()->Initialize(nullptr).Error() == ErrorCode::NotReady);
    CHECK(logs.Count(LogLevel::Error, NeedsShaperTemplate) == 1);
    CHECK(page.Value()->Canvas() == nullptr);
    CHECK(!page.Value()->SelfCheck({}));
}

TEST(GraphView_GalleryPageShowsSample) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<GraphGalleryPage>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
    REQUIRE(made);
    GraphGalleryPage& page = *made.Value();
    REQUIRE(page.Initialize(nullptr));
    CHECK(page.Initialize(nullptr).Error() == ErrorCode::AlreadyExists);
    REQUIRE(page.Canvas() != nullptr);
    CHECK(page.Sample().NodeCount() == GalleryNodeCount);
    CHECK(page.Sample().EdgeCount() == GalleryEdgeCount);

    // 자가 검사가 배치를 한 번 강제하고 노드·연결선 수를 맞춘다.
    CHECK(page.SelfCheck({}));
    GraphCanvas& canvas = *page.Canvas();
    CHECK(canvas.NodeElementCount() == GalleryNodeCount);
    CHECK(canvas.WireCount() == GalleryEdgeCount);
    // 선택 그림 표본 노드 하나가 선택돼 위에 그린다(NG5c).
    REQUIRE(canvas.Selection().Count() == 1);
    CHECK(canvas.IsSelected(page.Sample().SelectedNode()));
    CHECK(canvas.PaintedNodeAt(GalleryNodeCount - 1)->Content().node ==
          page.Sample().SelectedNode());

    // 위 줄 연결선 모양 고르기가 캔버스 모양을 바꾼다(GD-V37 — 기본 Curve). 쪽 원하는 크기는 고르기
    // 폭과 위 줄 높이를 담는다.
    ui::TextComboBox* combo = page.WireShapeCombo();
    REQUIRE(combo != nullptr);
    CHECK(canvas.WireShape() == editor::GraphWireShape::Curve);
    CHECK(page.GetDesiredSize().x >= combo->GetDesiredSize().x);
    CHECK(page.GetDesiredSize().y > combo->GetDesiredSize().y);
    REQUIRE(combo->Select(static_cast<int32>(editor::GraphWireShape::Line)));
    CHECK(canvas.WireShape() == editor::GraphWireShape::Line);
    REQUIRE(combo->Select(static_cast<int32>(editor::GraphWireShape::Curve)));
    CHECK(canvas.WireShape() == editor::GraphWireShape::Curve);

    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.disabled;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.issue == GraphNodeIssue::UnknownType;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              for (const editor::GraphNodePinContent& pin : content.inputs) {
                  if (pin.orphan && pin.connected) {
                      return true;
                  }
              }

              return false;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.advancedArrow;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.bubbleVisible;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.marked &&
                     content.markSeverity == nodegraph::GraphDiagnosticSeverity::Error;
          }) != nullptr);
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              return content.marked &&
                     content.markSeverity == nodegraph::GraphDiagnosticSeverity::Warning;
          }) != nullptr);
    // 통과 핀이 있는 비활성 노드다.
    CHECK(FindContent(canvas, [](const GraphNodeContent& content) noexcept {
              for (const editor::GraphNodePinContent& pin : content.inputs) {
                  if (content.disabled && pin.passThrough) {
                      return true;
                  }
              }

              return false;
          }) != nullptr);
}

// 고급 핀 화살표는 chevron 아이콘이다(11.4.10절 ME0b — UE GetAdvancedViewArrow): 접힌 노드는
// ChevronDown, 펼친 노드는 ChevronUp이고 화살표 줄 가운데 advancedArrowIconSize 상자, 핀 이름
// 글자색(비활성 노드는 disabledPinTextAlpha 곱하기)이며 삼각형 기록이 없다.
TEST(GraphView_NodePaintAdvancedArrow) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<GraphGalleryPage>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
    REQUIRE(made);
    GraphGalleryPage& page = *made.Value();
    REQUIRE(page.Initialize(nullptr));
    REQUIRE(page.SelfCheck({}));
    GraphCanvas& canvas = *page.Canvas();
    const GraphNodeElement* folded = nullptr;
    for (usize index = 0; index < canvas.NodeElementCount(); ++index) {
        const GraphNodeElement* node = canvas.NodeElementAt(index);
        if (node != nullptr && node->Layout().hasAdvancedArrow) {
            folded = node;
        }
    }

    REQUIRE(folded != nullptr);
    REQUIRE(!folded->Content().showAdvanced);
    REQUIRE(!folded->Content().disabled);
    const editor::GraphNodeStyle& style = canvas.NodeStyle();
    bool meshFree = false;
    CHECK(CountArrowIcons(*folded, style, ui::icons::ChevronDown, style.pinTextColor, allocator,
                          meshFree) == 1);
    CHECK(meshFree);
    CHECK(CountArrowIcons(*folded, style, ui::icons::ChevronUp, style.pinTextColor, allocator,
                          meshFree) == 0);

    // 펼친 비활성 노드다(캔버스 밖 노드 하나 — 펼침 상태와 비활성 알파만 다르다).
    GraphNodeElement expanded(allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
    GraphNodeContent content(allocator);
    content.advancedArrow = true;
    content.showAdvanced = true;
    content.disabled = true;
    REQUIRE(expanded.SetContent(static_cast<GraphNodeContent&&>(content), style));
    REQUIRE(expanded.Prepass(1.0f));
    REQUIRE(expanded.Arrange(ui::Geometry::Root(expanded.GetDesiredSize(), {})));
    REQUIRE(expanded.Layout().hasAdvancedArrow);
    LinearColor dimmedText = style.pinTextColor;
    dimmedText.a *= style.disabledPinTextAlpha;
    CHECK(CountArrowIcons(expanded, style, ui::icons::ChevronUp, dimmedText, allocator, meshFree) ==
          1);
    CHECK(meshFree);
    CHECK(CountArrowIcons(expanded, style, ui::icons::ChevronDown, dimmedText, allocator,
                          meshFree) == 0);
}

// 쪽을 부수면 캔버스가 모델을 놓는다(캔버스가 더 오래 살아도 표본 문서를 참조하지 않는다).
TEST(GraphView_GalleryPageReleasesModel) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    SharedPtr<GraphCanvas> canvas;
    {
        auto made = SharedPtr<GraphGalleryPage>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
        REQUIRE(made);
        REQUIRE(made.Value()->Initialize(nullptr));
        REQUIRE(made.Value()->Canvas() != nullptr);
        CHECK(made.Value()->Canvas()->Model().Get() != nullptr);
        canvas = made.Value()->CanvasRef();
    }

    REQUIRE(canvas.Get() != nullptr);
    CHECK(canvas->Model().Get() == nullptr);
}

// 갤러리 도메인 항목 "Constant Clamp"(schema BuildMenuActionCommands)를 캔버스 메뉴로 고르면 두
// 노드와 간선 하나가 Execute 하나(제목 = 항목 이름)로 들어오고 두 노드가 선택된다(GD-V48).
TEST(GraphView_GalleryPageDomainMenuEntry) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<GraphGalleryPage>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
    REQUIRE(made);
    GraphGalleryPage& page = *made.Value();
    REQUIRE(page.Initialize(nullptr));
    // 메뉴는 팝업 층이 있어야 열린다 — 쪽을 Overlay 뿌리에 두고 한 번 그린다.
    auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    REQUIRE(overlay);
    REQUIRE(overlay.Value()->TryAddChild(made.Value()));
    ui::Application app(allocator);
    app.SetRoot(overlay.Value());
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(GalleryMenuViewport, {}), 1));
    GraphCanvas& canvas = *page.Canvas();
    auto wrapped =
        SharedPtr<GraphForwardingModel>::TryMake(allocator, allocator, page.Sample().Model());
    REQUIRE(wrapped);
    REQUIRE(wrapped.Value()->Listen());
    REQUIRE(canvas.SetModel(SharedPtr<editor::GraphViewModel>(wrapped.Value())));

    const usize nodes = page.Sample().NodeCount();
    const usize edges = page.Sample().EdgeCount();
    REQUIRE(canvas.OpenActionMenu(Vec2(0, 0), {}));
    GraphActionMenu* opened = canvas.OpenedActionMenu();
    REQUIRE(opened != nullptr);
    REQUIRE(opened->SetSearch("constant clamp"));
    REQUIRE(opened->SelectedEntry());
    CHECK(opened->EntryAt(*opened->SelectedEntry()).displayName == "Constant Clamp");
    REQUIRE(opened->Confirm());
    CHECK(!canvas.ActionMenuOpen());
    CHECK(wrapped.Value()->executes == 1);
    CHECK(wrapped.Value()->lastTitle.View() == "Constant Clamp");
    {
        auto read = wrapped.Value()->Read();
        REQUIRE(read);
        usize nodeCount = 0;
        usize edgeCount = 0;
        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            nodeCount += graph.nodes.Size();
            edgeCount += graph.edges.Size();
        }

        CHECK(nodeCount == nodes + 2);
        CHECK(edgeCount == edges + 1);
    }

    CHECK(canvas.Selection().Count() == 2);
}

} // namespace graph_gallery_page_tests_file
