#include "../Private/GraphZoomText.h"
#include "GraphCanvasTestBench.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <UiCore/CursorService.h>
#include <UiCore/InputMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 캔버스 시험이다(Docs/Design/NodeGraph 11.4절 NG5a): 창 없는 Application으로 첫 배치의 전체
// 보기, 휠 확대(커서 점 고정·1:1 멈춤·Ctrl로 넘기 — RouteKey), 오른쪽 끌기 pan(capture·놓을 때
// 커서 자리), 문턱 아래 오른쪽 클릭은 pan이 아니고 문맥 메뉴 요청, 그래프 전환과 보기 상태 왕복,
// 지금 그래프가 사라지면(undo) 주 그래프로 돌아감.

using namespace rocks;

namespace graph_canvas_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphDefaultZoomLevel;
using editor::GraphMutatorModel;
using editor::GraphViewTransform;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;
using ui::Application;
using ui::Geometry;
using ui::PointerEvent;
using ui::PointerEventType;

namespace {

constexpr Guid ExtraGraph = Id(91);
constexpr float Tolerance = 1e-3f;

bool Near(Vec2 a, Vec2 b, float tolerance = Tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance;
}

// 잠금·풀기 호출을 적는 가짜 커서 서비스다.
class CursorProbe final : public ui::CursorService {
public:
    Result<void> LockPointer(Vec2 at) noexcept override {
        (void)at;
        ++locks;
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2 releaseAt) noexcept override {
        ++unlocks;
        releasedAt = releaseAt;
    }

    int locks = 0;
    int unlocks = 0;
    Vec2 releasedAt{};
};

} // namespace

// 첫 배치에서 주 그래프 전체 보기: 표본 주 그래프 노드(위치 x 100–210, y −20 — 측정 상자)와 주석
// 상자(0, 0 — 400 × 200)의 합은 여백을 더해도 패널보다 작아 1:1에 들어가고, 합의 가운데가 패널
// 가운데다. 격자선이 있다.
TEST(GraphView_CanvasFitsOnFirstArrange) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.Graph() == SampleMain);
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    const Optional<Vec2> center =
        bench.NodeBoxCenter(SampleMain, Box2<float>({0.0f, 0.0f}, {400.0f, 200.0f}));
    REQUIRE(center.HasValue());
    CHECK(Near(canvas.View().Center(CanvasViewport), *center));
    CHECK(!canvas.GridLines().IsEmpty());
    CHECK(bench.viewChanges == 1);
}

// 휠: 커서 아래 그래프 점이 제자리이고, 1:1에서 Ctrl 없이 오르지 않으며 Ctrl을 누르면 넘는다.
TEST(GraphView_CanvasWheelZoom) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const Vec2 cursor{200, 150};
    const Vec2 grabbed = canvas.View().PanelToGraph(cursor);

    REQUIRE(bench.Wheel(cursor, -1));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel - 1);
    CHECK(Near(canvas.View().PanelToGraph(cursor), grabbed));
    REQUIRE(bench.Wheel(cursor, 0.2f));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    REQUIRE(bench.Wheel(cursor, 1));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);

    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.Wheel(cursor, 1));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel + 1);
    CHECK(Near(canvas.View().PanelToGraph(cursor), grabbed));
    // 1:1 위에서는 Ctrl 없이 자유롭다.
    REQUIRE(bench.Wheel(cursor, 2));
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel + 3);
    REQUIRE(bench.Paint());
}

// 오른쪽 끌기: 그래프가 커서를 따라가고(1:1에서 30, 10 px), 놓으면 capture를 풀며 커서를 누른
// 그래프 점의 지금 자리에 둔다. 문맥 메뉴는 없다.
TEST(GraphView_CanvasRightDragPans) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphViewTransform before = canvas.View();
    const Vec2 press{100, 100};
    const Vec2 grabbed = before.PanelToGraph(press);

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    CHECK(canvas.Panning());
    REQUIRE(bench.Pointer(PointerEventType::Move, {115, 104}, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Move, {130, 110}, input::MouseButton::Right));
    CHECK(Near(canvas.View().GraphToPanel(grabbed), {130, 110}));
    REQUIRE(bench.Pointer(PointerEventType::Up, {130, 110}, input::MouseButton::Right));
    CHECK(!canvas.Panning());
    CHECK(bench.menus == 0);
    REQUIRE(bench.Paint());
}

// 문턱 아래 오른쪽 클릭은 pan이 아니고 문맥 메뉴 요청이다(누른 그래프 점).
TEST(GraphView_CanvasRightClickRequestsMenu) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphViewTransform before = canvas.View();
    const Vec2 press{300, 200};

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(bench.menus == 1);
    CHECK(Near(bench.menuPoint, before.PanelToGraph(press)));
    CHECK(canvas.View() == before);

    // 문턱보다 크게 움직이면 메뉴가 아니다.
    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Move, {press.x + ui::PointerDragThreshold + 2, press.y},
                          input::MouseButton::Right));
    REQUIRE(bench.Pointer(PointerEventType::Up, {press.x + ui::PointerDragThreshold + 2, press.y},
                          input::MouseButton::Right));
    CHECK(bench.menus == 1);
    CHECK(!(canvas.View() == before));
}

// 그래프 전환: 처음 보는 하위 그래프는 전체 보기, 돌아오면 보던 자리. 없는 그래프는 NotFound.
TEST(GraphView_CanvasSwitchGraphKeepsViews) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    REQUIRE(bench.Wheel({50, 60}, -3));
    const GraphViewTransform mainView = canvas.View();

    REQUIRE(canvas.SetGraph(SampleCollapsed));
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == SampleCollapsed);
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    // 하위 그래프 노드 측정 상자 합의 가운데다.
    const Optional<Vec2> center = bench.NodeBoxCenter(SampleCollapsed);
    REQUIRE(center);
    CHECK(Near(canvas.View().Center(CanvasViewport), *center));

    REQUIRE(canvas.SetGraph(SampleMain));
    CHECK(canvas.View() == mainView);
    auto missing = canvas.SetGraph(Id(4242));
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(canvas.Graph() == SampleMain);
}

// 맞추기 전의 보기: 배치 전에 정한 보기(SetView)가 대기 중인 전체 보기보다 앞서고, 배치 전에 떠난
// 그래프는 보기를 저장하지 않아 다시 오면 전체 보기다.
TEST(GraphView_CanvasPendingFitYields) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphViewTransform chosen;
    chosen.viewOffset = {-40, -70};
    chosen.zoomLevel = GraphDefaultZoomLevel - 2;

    REQUIRE(canvas.SetGraph(SampleCollapsed));
    canvas.SetView(chosen);
    REQUIRE(bench.Paint());
    CHECK(canvas.View() == chosen);

    // 맞추기 전에 떠났다가 돌아온다.
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(bench.Paint());
    GraphCommandList list(bench.env.allocator);
    REQUIRE(list.AddGraph(ExtraGraph, GraphRole::DomainDefined, 1, "Sub"));
    REQUIRE(list.AddNode(ExtraGraph, MakeNode(bench.env, Id(92), bench.env.typeAdd),
                         MakeLayout(bench.env, Id(92), 1000, 500)));
    REQUIRE(bench.model->Execute(list, Text::FromValue("Add Graph")).IsSuccess());
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(canvas.SetGraph(SampleMain));
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(bench.Paint());
    CHECK(canvas.View().zoomLevel == GraphDefaultZoomLevel);
    // 노드(1000, 500)의 측정 상자 가운데다.
    const Optional<Box2<float>> bounds = canvas.NodeBounds(Id(92));
    REQUIRE(bounds);
    CHECK(Near(bounds->min, {1000, 500}));
    CHECK(Near(canvas.View().Center(CanvasViewport), bounds->Center()));
}

// 끈 뒤 놓으면 커서 서비스가 누른 그래프 점의 지금 패널 자리(창 좌표)로 커서를 돌린다.
TEST(GraphView_CanvasPanReleasesCursorAtGrabbedPoint) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    auto cursor = SharedPtr<CursorProbe>::TryMake(bench.env.allocator);
    REQUIRE(cursor && bench.app.SetCursorService(cursor.Value()));
    GraphCanvas& canvas = *bench.canvas;
    const Vec2 press{100, 100};
    const Vec2 grabbed = canvas.View().PanelToGraph(press);

    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    CHECK(cursor.Value()->locks == 1);
    PointerEvent relative{.type = PointerEventType::Move, .position = press};
    relative.hasDelta = true;
    relative.delta = {30, 10};
    REQUIRE(bench.app.RoutePointer(relative));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(Near(canvas.View().GraphToPanel(grabbed), {130, 110}));
    CHECK(cursor.Value()->unlocks == 1 && Near(cursor.Value()->releasedAt, {130, 110}));

    // 패널 밖으로 밀린 점은 패널 가장자리로 자른다.
    REQUIRE(bench.Pointer(PointerEventType::Down, press, input::MouseButton::Right));
    relative.delta = {-400, 0};
    REQUIRE(bench.app.RoutePointer(relative));
    REQUIRE(bench.Pointer(PointerEventType::Up, press, input::MouseButton::Right));
    CHECK(cursor.Value()->unlocks == 2 && Near(cursor.Value()->releasedAt, {0, 100}));
    bench.app.Shutdown();
}

// 모서리 글: 오른쪽 아래에 놓이고, 글을 바꾸면 하나만 남고, 빈 글은 없앤다.
TEST(GraphView_CanvasCornerText) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.CornerLabel() == nullptr);
    canvas.SetCornerText(Text(Invariant("MATERIAL")));
    REQUIRE(bench.Paint());
    const ui::TextLabel* label = canvas.CornerLabel();
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "MATERIAL");
    // 오른쪽 아래에 가장자리와 같은 거리로 놓인다.
    const auto placed = label->GetGeometry().WindowBounds();
    REQUIRE(placed);
    const Box2<float>& bounds = placed.Value();
    CHECK(bounds.max.x < CanvasViewport.x && bounds.max.y < CanvasViewport.y);
    CHECK(math::Abs((CanvasViewport.x - bounds.max.x) - (CanvasViewport.y - bounds.max.y)) <=
          Tolerance);
    CHECK(bounds.min.x > CanvasViewport.x * 0.25f && bounds.min.y > CanvasViewport.y * 0.5f);
    // 글을 바꾸면 하나만 남고, 빈 글은 없앤다.
    canvas.SetCornerText(Text(Invariant("LAYER")));
    REQUIRE(bench.Paint());
    REQUIRE(canvas.CornerLabel() != nullptr);
    CHECK(canvas.CornerLabel()->GetText() == "LAYER");
    canvas.SetCornerText(Text());
    CHECK(canvas.CornerLabel() == nullptr);
    CHECK(bench.Paint());
}

// 확대 글: 단계를 바꾸면 또렷해졌다가 1초 동안 바래고, 같은 단계에서는 다시 또렷해지지 않는다.
TEST(GraphView_CanvasZoomText) {
    CHECK(editor::ComputeGraphZoomTextOpacity(0.0) == 1.0f);
    CHECK(editor::ComputeGraphZoomTextOpacity(editor::GraphZoomTextFadePeriod * 0.25) == 1.0f);
    CHECK(math::Abs(editor::ComputeGraphZoomTextOpacity(editor::GraphZoomTextFadePeriod * 0.5) -
                    0.75f) <= Tolerance);
    CHECK(editor::ComputeGraphZoomTextOpacity(editor::GraphZoomTextFadePeriod * 9.0) == 0.25f);

    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphViewTransform view = canvas.View();
    view.zoomLevel = GraphDefaultZoomLevel - 2;
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    const ui::TextLabel* label = canvas.ZoomLabel();
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Zoom -2" && label->GetRenderOpacity() == 1.0f);
    const auto placed = label->GetGeometry().WindowBounds();
    REQUIRE(placed);
    CHECK(math::Abs(CanvasViewport.x - placed.Value().max.x - 5.0f) <= Tolerance &&
          math::Abs(placed.Value().min.y - 5.0f) <= Tolerance);

    const auto wait = [&bench](double seconds) noexcept {
        bench.clock.Advance(seconds);
        bench.app.BeginFrame();
        return bench.Paint();
    };
    REQUIRE(wait(editor::GraphZoomTextFadePeriod * 0.5));
    CHECK(math::Abs(canvas.ZoomLabel()->GetRenderOpacity() - 0.75f) <= Tolerance);
    REQUIRE(wait(editor::GraphZoomTextFadePeriod));
    CHECK(canvas.ZoomLabel()->GetRenderOpacity() == 0.25f);

    // 옮기기만 하면 그대로다.
    view.viewOffset = view.viewOffset + Vec2{10, 0};
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.ZoomLabel()->GetRenderOpacity() == 0.25f);
    view.zoomLevel = GraphDefaultZoomLevel;
    canvas.SetView(view);
    REQUIRE(bench.Paint());
    CHECK(canvas.ZoomLabel()->GetText() == "Zoom 1:1" &&
          canvas.ZoomLabel()->GetRenderOpacity() == 1.0f);

    canvas.SetShowsZoomText(false);
    REQUIRE(bench.Paint());
    CHECK(canvas.ZoomLabel() == nullptr);
    canvas.SetShowsZoomText(true);
    REQUIRE(bench.Paint());
    CHECK(canvas.ZoomLabel() != nullptr);
    REQUIRE(canvas.SetModel({}) && bench.Paint());
    CHECK(canvas.ZoomLabel() == nullptr);
}

// 읽기 전용 글: 고칠 수 없을 때만 오른쪽 위에 있고, 끄면 없다.
TEST(GraphView_CanvasReadOnlyText) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.ReadOnlyLabel() == nullptr);
    canvas.SetReadOnly(true);
    REQUIRE(bench.Paint());
    const ui::TextLabel* label = canvas.ReadOnlyLabel();
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "READ-ONLY");
    const auto placed = label->GetGeometry().WindowBounds();
    REQUIRE(placed);
    CHECK(math::Abs(CanvasViewport.x - placed.Value().max.x - 20.0f) <= Tolerance &&
          math::Abs(placed.Value().min.y - 20.0f) <= Tolerance);

    canvas.SetShowsReadOnlyText(false);
    REQUIRE(bench.Paint());
    CHECK(canvas.ReadOnlyLabel() == nullptr);
    canvas.SetShowsReadOnlyText(true);
    REQUIRE(bench.Paint());
    CHECK(canvas.ReadOnlyLabel() != nullptr);
    canvas.SetReadOnly(false);
    REQUIRE(bench.Paint());
    CHECK(canvas.ReadOnlyLabel() == nullptr);
    canvas.SetReadOnly(true);
    REQUIRE(canvas.SetModel({}) && bench.Paint());
    CHECK(canvas.ReadOnlyLabel() == nullptr);
}

// 알림: 왼쪽 위에 뜨고, 누름을 받지 않고, 글을 바꾸면 하나만 남고, 빈 글은 없앤다.
TEST(GraphView_CanvasNotice) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    CHECK(canvas.NoticeBox() == nullptr);
    canvas.SetNotice(Text(Invariant("Old")));
    REQUIRE(bench.Paint());
    const ui::Element* box = canvas.NoticeBox();
    REQUIRE(box != nullptr);
    CHECK(box->GetVisibility() == ui::Visibility::HitTestInvisible);
    const auto placed = box->GetGeometry().WindowBounds();
    REQUIRE(placed);
    const Box2<float> bounds = placed.Value();
    CHECK(bounds.min.x > 0.0f && math::Abs(bounds.min.x - bounds.min.y) <= Tolerance);
    CHECK(bounds.max.x < CanvasViewport.x * 0.5f && bounds.max.y < CanvasViewport.y * 0.5f);

    canvas.SetNotice(Text(Invariant("A longer notice")));
    REQUIRE(bench.Paint() && canvas.NoticeBox() != nullptr);
    const auto longer = canvas.NoticeBox()->GetGeometry().WindowBounds();
    REQUIRE(longer);
    CHECK(longer.Value().max.x > bounds.max.x && longer.Value().min.x == bounds.min.x);
    canvas.SetNotice(Text());
    CHECK(canvas.NoticeBox() == nullptr);
    CHECK(bench.Paint());
}

// 보던 그래프가 문서에서 사라지면(더한 그래프의 undo) 다음 배치에서 주 그래프로 돌아간다.
TEST(GraphView_CanvasReturnsWhenGraphRemoved) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    GraphCommandList list(bench.env.allocator);
    REQUIRE(list.AddGraph(ExtraGraph, GraphRole::DomainDefined, 1, "Sub"));
    REQUIRE(bench.model->Execute(list, Text::FromValue("Add Graph")).IsSuccess());
    REQUIRE(canvas.SetGraph(ExtraGraph));
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == ExtraGraph);

    REQUIRE(bench.model->Undo().IsSuccess());
    REQUIRE(bench.Paint());
    CHECK(canvas.Graph() == SampleMain);
}

} // namespace graph_canvas_tests_file
