#include "../Private/GraphGalleryPage.h"
#include "GraphViewTestLogs.h"
#include "GraphViewTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/TextComboBox.h>

// 갤러리 "Node Graph" 쪽 시험이다(Docs/Design/NodeGraph 11.4절 NG5b3 — 창 없이): 셰이퍼 없으면
// NotReady와 Error 로그 하나, 쪽이 표본을 세워 캔버스에 붙이고 자가 검사(캡처 없이)가 노드·연결선
// 수를 맞추며, 표본이 담기로 한 모양(비활성·자리 노드·고아 핀·고급 화살표·말풍선·진단 둘)이 노드
// 내용에 있고, 쪽을 부수면 캔버스가 모델을 놓는다.

using namespace rocks;

namespace graph_gallery_page_tests_file {

using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphNodeContent;
using editor::GraphNodeElement;
using editor::GraphNodeIssue;
using editor::test::GraphViewTestLogs;
using editor::test::GraphViewTestShaper;

namespace {

// 표본 노드·간선 수다(GraphGallerySample — 계산 줄·흐름 줄·자리 노드).
constexpr usize GalleryNodeCount = 9;
constexpr usize GalleryEdgeCount = 10;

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

} // namespace

TEST(GraphView_GalleryPageNeedsShaper) {
    GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    auto page = SharedPtr<GraphGalleryPage>::TryMake(allocator, allocator,
                                                     SharedPtr<ui::TextShaper>(), ModuleLease());
    REQUIRE(page);
    CHECK(page.Value()->Initialize().Error() == ErrorCode::NotReady);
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
    REQUIRE(page.Initialize());
    CHECK(page.Initialize().Error() == ErrorCode::AlreadyExists);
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
        REQUIRE(made.Value()->Initialize());
        REQUIRE(made.Value()->Canvas() != nullptr);
        CHECK(made.Value()->Canvas()->Model().Get() != nullptr);
        canvas = made.Value()->CanvasRef();
    }

    REQUIRE(canvas.Get() != nullptr);
    CHECK(canvas->Model().Get() == nullptr);
}

} // namespace graph_gallery_page_tests_file
