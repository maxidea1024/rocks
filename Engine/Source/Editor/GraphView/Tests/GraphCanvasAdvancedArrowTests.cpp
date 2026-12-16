#include "../Private/GraphGalleryPage.h"
#include "GraphForwardingModel.h"
#include "GraphViewTestIconProbe.h"
#include "GraphViewTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 고급 핀 화살표 펼치기·접기 시험이다(Docs/Design/NodeGraph 11.4.11절 ME0c): 갤러리 표본의 접힌
// 노드에 실제 포인터 사건을 보내 클릭(놓을 때 줄 위 — SetLayout 하나·undo 하나·선택 그대로),
// 취소(줄 밖 놓기·Esc·capture 상실·읽기 전용), 줄로 돌아와 놓기, 한 프레임 두 클릭, hover·누름
// 바탕(펼친 뒤·떠나기·다시 만들기), 적중 종류, 공개 함수의 거짓 경우를 본다.

using namespace rocks;

namespace graph_canvas_advanced_arrow_tests_file {

using editor::GraphAdvancedArrowState;
using editor::GraphCanvas;
using editor::GraphGalleryPage;
using editor::GraphHitKind;
using editor::GraphNodeElement;
using editor::test::GraphForwardingModel;
using editor::test::GraphViewTestIconProbe;
using editor::test::GraphViewTestShaper;

namespace {

// 창 크기다(갤러리 쪽 전체가 들어간다).
constexpr Vec2 ArrowViewport{1000, 700};
// 색·자리 비교 허용 오차다.
constexpr float ArrowTestTolerance = 1e-3f;
// 누른 채 움직이는 거리다(창 화소 — drag 문턱보다 크다).
constexpr float ArrowDragDistance = 40.0f;
// 줄 밖 점의 노드 로컬 세로 자리다(제목 줄 안).
constexpr float ArrowTitlePointY = 4.0f;
// Low 상세가 되는 배율이다(핀을 그리지 않는 등급 — 시험은 Detail()로 다시 확인한다).
constexpr float ArrowLowDetailZoom = 0.225f;

// 갤러리 쪽을 창 하나에 띄우고 모델을 감싸 Execute 제목·횟수를 센다.
struct ArrowBench {
    bool Make() noexcept {
        auto made = SharedPtr<GraphGalleryPage>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ModuleLease());
        if (!shaper || !made || !made.Value()->Initialize(nullptr)) {
            return false;
        }

        page = made.Value();
        auto madeOverlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!madeOverlay || !madeOverlay.Value()->TryAddChild(page)) {
            return false;
        }

        overlay = madeOverlay.Value();
        app.SetRoot(overlay);
        if (!Frame()) {
            return false;
        }

        auto madeModel =
            SharedPtr<GraphForwardingModel>::TryMake(allocator, allocator, page->Sample().Model());
        if (!madeModel || !madeModel.Value()->Listen()) {
            return false;
        }

        model = madeModel.Value();
        if (!Canvas().SetModel(SharedPtr<editor::GraphViewModel>(model)) || !Frame()) {
            return false;
        }

        for (usize index = 0; index < Canvas().NodeElementCount(); ++index) {
            const GraphNodeElement* node = Canvas().NodeElementAt(index);
            if (node != nullptr && node->Content().advancedArrow) {
                folded = node->Content().node;
            } else if (node != nullptr) {
                plain = node->Content().node;
            }
        }

        return !(folded == Guid{}) && !(plain == Guid{});
    }

    GraphCanvas& Canvas() noexcept {
        return *page->Canvas();
    }

    // 호스트 프레임 순서다(합성 이동 뒤 배치·그리기).
    bool Frame() noexcept {
        return static_cast<bool>(app.SynthesizePointerMoves()) &&
               static_cast<bool>(app.UpdatePaintCache(ui::Geometry::Root(ArrowViewport, {}), 1));
    }

    const GraphNodeElement& Folded() noexcept {
        return *Canvas().FindNodeElement(folded);
    }

    // 접힌 노드 로컬 점의 창 좌표다.
    Vec2 Window(Vec2 nodeLocal) noexcept {
        const Vec2 graph = Folded().GraphPosition() + nodeLocal;
        return Canvas().GetGeometry().render.Apply(Canvas().View().GraphToPanel(graph));
    }

    Vec2 ArrowPoint() noexcept {
        return Window(Folded().Layout().advancedArrow.Center());
    }

    Vec2 TitlePoint() noexcept {
        return Window(Vec2{Folded().Layout().size.x * 0.5f, ArrowTitlePointY});
    }

    // 창 좌표 사건을 보내고 한 프레임 그린다.
    bool Pointer(ui::PointerEventType type, Vec2 at,
                 input::MouseButton button = input::MouseButton::Left) noexcept {
        ui::PointerEvent event{type, at};
        event.button = button;
        return static_cast<bool>(app.RoutePointer(event)) && Frame();
    }

    bool Click(Vec2 at) noexcept {
        return Pointer(ui::PointerEventType::Down, at) && Pointer(ui::PointerEventType::Up, at);
    }

    bool Shown() noexcept {
        return Folded().Content().showAdvanced;
    }

    // 접힌 노드를 그려 화살표 줄 상자에 color 둥근 바탕이 몇 개인지 센다.
    usize ArrowBacks(LinearColor color) noexcept {
        ui::PaintList list(allocator);
        const GraphNodeElement& node = Folded();
        ui::AffineTransform2D inverse;
        if (!node.OnPaint(list, 0) || !node.GetGeometry().layout.TryInverse(inverse)) {
            return 0;
        }

        const Box2<float> row = node.Layout().advancedArrow;
        usize count = 0;
        for (const ui::PaintBox& box : list.Boxes()) {
            const Vec2 origin = inverse.Apply(box.geometry.layout.Apply(Vec2{0, 0}));
            const bool placed =
                math::Abs(origin.x - row.min.x) <= ArrowTestTolerance &&
                math::Abs(origin.y - row.min.y) <= ArrowTestTolerance &&
                math::Abs(box.geometry.size.x - row.Size().x) <= ArrowTestTolerance &&
                math::Abs(box.geometry.size.y - row.Size().y) <= ArrowTestTolerance;
            const bool colored = math::Abs(box.color.r - color.r) <= ArrowTestTolerance &&
                                 math::Abs(box.color.g - color.g) <= ArrowTestTolerance &&
                                 math::Abs(box.color.b - color.b) <= ArrowTestTolerance &&
                                 math::Abs(box.color.a - color.a) <= ArrowTestTolerance;
            if (placed && colored && box.roundedBox) {
                ++count;
            }
        }

        return count;
    }

    // 접힌 노드를 그려 지금 chevron 그림이 color로 몇 번 칠해졌는지 센다.
    usize ArrowIcons(LinearColor color) noexcept {
        ui::PaintList list(allocator);
        GraphViewTestIconProbe probe;
        list.SetVectorImageResolver(&probe);
        const GraphNodeElement& node = Folded();
        if (!node.OnPaint(list, 0)) {
            return 0;
        }

        const SlotHandle chevron = GraphViewTestIconProbe::ResourceOf(
            node.Content().showAdvanced ? ui::icons::ChevronUp : ui::icons::ChevronDown);
        usize count = 0;
        for (const ui::PaintBox& box : list.Boxes()) {
            if (box.resource == chevron && math::Abs(box.color.r - color.r) <= ArrowTestTolerance &&
                math::Abs(box.color.g - color.g) <= ArrowTestTolerance &&
                math::Abs(box.color.b - color.b) <= ArrowTestTolerance &&
                math::Abs(box.color.a - color.a) <= ArrowTestTolerance) {
                ++count;
            }
        }

        return count;
    }

    SystemAllocator allocator;
    Result<SharedPtr<GraphViewTestShaper>> shaper =
        SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
    SharedPtr<GraphGalleryPage> page;
    SharedPtr<ui::Overlay> overlay;
    ui::Application app{allocator};
    SharedPtr<GraphForwardingModel> model;
    Guid folded;
    Guid plain;
};

} // namespace

// 화살표 줄 클릭은 펼침을 뒤집고 undo 하나를 남긴다(제목은 펼침 여부). 선택은 그대로다.
TEST(GraphView_CanvasAdvancedArrowToggle) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(!bench.Shown());
    const usize selected = canvas.Selection().Count();
    const bool foldedSelected = canvas.IsSelected(bench.folded);

    const Vec2 position = bench.Folded().GraphPosition();
    const float foldedRowY = bench.Folded().Layout().advancedArrow.min.y;

    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    REQUIRE(bench.Click(bench.ArrowPoint()));
    CHECK(bench.Shown());
    CHECK(bench.model->executes == 1);
    CHECK(bench.model->lastTitle.View() == "Show Advanced Pins");
    CHECK(canvas.Selection().Count() == selected);
    CHECK(canvas.IsSelected(bench.folded) == foldedSelected);
    // 배치의 다른 필드(위치)는 그대로다.
    CHECK(math::Abs(bench.Folded().GraphPosition().x - position.x) <= ArrowTestTolerance);
    CHECK(math::Abs(bench.Folded().GraphPosition().y - position.y) <= ArrowTestTolerance);
    // 펼치면 줄이 내려가 놓은 자리는 더는 줄 위가 아니다 — 바탕이 없다(다음 프레임에도).
    CHECK(bench.Folded().Layout().advancedArrow.min.y > foldedRowY);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Frame());
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    CHECK(bench.ArrowBacks(canvas.NodeStyle().advancedArrowHoverColor) == 0);
    // 새 줄로 옮기면 hover 바탕이다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Hovered);

    REQUIRE(bench.Click(bench.ArrowPoint()));
    CHECK(!bench.Shown());
    CHECK(bench.model->executes == 2);
    CHECK(bench.model->lastTitle.View() == "Hide Advanced Pins");

    REQUIRE(canvas.UndoEdit());
    REQUIRE(bench.Frame());
    CHECK(bench.Shown());
}

// 줄 밖에서 놓기·Esc·문턱 넘는 이동·읽기 전용은 바꾸지 않는다(노드도 움직이지 않는다).
TEST(GraphView_CanvasAdvancedArrowCancel) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    const Vec2 position = bench.Folded().GraphPosition();

    // 누른 채 줄 밖(제목)으로 나가 놓는다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.TitlePoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.TitlePoint()));
    CHECK(!bench.Shown());
    CHECK(bench.model->executes == 0);

    // Esc 뒤 줄 위에서 놓아도 바꾸지 않는다.
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    ui::KeyChord chord;
    chord.key = input::Key::Escape;
    CHECK(canvas.SendKey(0, input::InputEvent::KeyDown(input::Key::Escape), chord).IsHandled());
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint()));
    CHECK(!bench.Shown());
    CHECK(bench.model->executes == 0);

    // 문턱을 넘겨 움직여도 drag가 아니다(노드 자리 그대로).
    const Vec2 far = bench.ArrowPoint() + Vec2{ArrowDragDistance, ArrowDragDistance};
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, far));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, far));
    CHECK(bench.model->executes == 0);
    CHECK(math::Abs(bench.Folded().GraphPosition().x - position.x) <= ArrowTestTolerance);
    CHECK(math::Abs(bench.Folded().GraphPosition().y - position.y) <= ArrowTestTolerance);

    // capture를 잃으면 누름이 끝난다(줄 위에서 놓아도 바꾸지 않는다).
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    canvas.OnPointerCaptureLost(ui::PointerSource::Mouse, 0, 0);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint()));
    CHECK(!bench.Shown());
    CHECK(bench.model->executes == 0);

    // 읽기 전용이면 누름은 노드 누름이다(바꾸지 않고 그 노드 하나를 고른다).
    const Guid others[] = {bench.plain};
    canvas.SetSelection(others);
    bench.model->readOnly = true;
    REQUIRE(bench.Click(bench.ArrowPoint()));
    CHECK(!bench.Shown());
    CHECK(bench.model->executes == 0);
    CHECK(canvas.Selection().Count() == 1 && canvas.IsSelected(bench.folded));
}

// 문턱을 넘겨 나갔다가 줄로 돌아와 놓으면 바꾼다(누름이 drag·marquee로 바뀌지 않는다).
TEST(GraphView_CanvasAdvancedArrowDragBack) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    const Vec2 arrow = bench.ArrowPoint();
    const Vec2 far = arrow + Vec2{ArrowDragDistance, ArrowDragDistance};
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, arrow));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, far));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, arrow));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, arrow));
    CHECK(bench.Shown());
    CHECK(bench.model->executes == 1);
}

// 한 프레임 안의 두 클릭은 문서 값을 차례로 뒤집는다(캔버스가 따라오기 전이라도 빈 undo가 없다).
// 공개 함수도 다음 배치 전에 같은 상태를 다시 주면 거짓이다.
TEST(GraphView_CanvasAdvancedArrowSameFrame) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    const Vec2 arrow = bench.ArrowPoint();
    const auto route = [&](ui::PointerEventType type) noexcept {
        ui::PointerEvent event{type, arrow};
        event.button = input::MouseButton::Left;
        return static_cast<bool>(bench.app.RoutePointer(event));
    };
    REQUIRE(route(ui::PointerEventType::Down) && route(ui::PointerEventType::Up));
    REQUIRE(route(ui::PointerEventType::Down) && route(ui::PointerEventType::Up));
    CHECK(bench.model->executes == 2);
    CHECK(bench.model->lastTitle.View() == "Hide Advanced Pins");
    REQUIRE(bench.Frame());
    CHECK(!bench.Shown());

    GraphCanvas& canvas = bench.Canvas();
    CHECK(canvas.SetAdvancedPinsShown(bench.folded, true));
    CHECK(!canvas.SetAdvancedPinsShown(bench.folded, true));
    CHECK(bench.model->executes == 3);
    REQUIRE(bench.Frame());
    CHECK(bench.Shown());
}

// 올리면 hover 바탕, 누르면 누름 바탕, 누른 채 나가면 바탕 없음, 떠나면 없음이다. 읽기 전용은
// 바탕이 없다.
TEST(GraphView_CanvasAdvancedArrowHover) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    const editor::GraphNodeStyle& style = canvas.NodeStyle();

    // 평소 chevron은 핀 글자색이고, 바탕이 깔리면 흰색이다.
    CHECK(bench.ArrowIcons(style.pinTextColor) == 1);
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Hovered);
    CHECK(bench.ArrowBacks(style.advancedArrowHoverColor) == 1);
    CHECK(bench.ArrowIcons(style.advancedArrowActiveIconColor) == 1);
    CHECK(canvas.HoveredNode() && *canvas.HoveredNode() == bench.folded);

    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    CHECK(bench.ArrowBacks(style.advancedArrowPressedColor) == 1);
    CHECK(bench.ArrowBacks(style.advancedArrowHoverColor) == 0);
    CHECK(bench.ArrowIcons(style.advancedArrowActiveIconColor) == 1);

    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.TitlePoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    CHECK(bench.ArrowBacks(style.advancedArrowPressedColor) == 0);
    CHECK(bench.ArrowIcons(style.pinTextColor) == 1);
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.TitlePoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.TitlePoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);

    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.TitlePoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    CHECK(bench.ArrowBacks(style.advancedArrowHoverColor) == 0);

    // 캔버스를 떠나면 hover 바탕은 지운다. 누르는 중이면 누름 바탕을 둔다(capture가 받는다).
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    canvas.OnMouseLeave(0);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    canvas.OnMouseLeave(0);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    // 누르는 중에 읽기 전용이 되면 바탕을 걸지 않는다.
    bench.model->readOnly = true;
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.TitlePoint()));
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    CHECK(!bench.Shown());

    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    CHECK(bench.ArrowBacks(style.advancedArrowHoverColor) == 0);
}

// 노드를 전부 다시 만들어도(스타일 바꾸기) 누르는 중의 누름 바탕은 새 Element에 남고, hover 바탕은
// 지운다(다음 포인터 이동이 다시 건다).
TEST(GraphView_CanvasAdvancedArrowRebuild) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    REQUIRE(bench.Pointer(ui::PointerEventType::Move, bench.ArrowPoint()));
    REQUIRE(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Hovered);
    const uint64 rebuilds = canvas.NodeRebuildCount();
    canvas.SetNodeStyle(canvas.NodeStyle());
    REQUIRE(bench.app.UpdatePaintCache(ui::Geometry::Root(ArrowViewport, {}), 1));
    CHECK(canvas.NodeRebuildCount() == rebuilds + 1);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
    REQUIRE(bench.Frame());
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Hovered);

    REQUIRE(bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint()));
    canvas.SetNodeStyle(canvas.NodeStyle());
    REQUIRE(bench.Frame());
    CHECK(canvas.NodeRebuildCount() == rebuilds + 2);
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Pressed);
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint()));
    CHECK(bench.Shown());
}

// 줄 위는 AdvancedArrow(Low 상세는 Node)이고, 오른쪽 클릭은 노드 문맥 메뉴다.
TEST(GraphView_CanvasAdvancedArrowHit) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    const Vec2 panel = canvas.View().GraphToPanel(bench.Folded().GraphPosition() +
                                                  bench.Folded().Layout().advancedArrow.Center());
    editor::GraphHit hit = canvas.HitTestGraph(panel);
    CHECK(hit.kind == GraphHitKind::AdvancedArrow);
    CHECK(hit.node == bench.folded);

    REQUIRE(
        bench.Pointer(ui::PointerEventType::Down, bench.ArrowPoint(), input::MouseButton::Right));
    REQUIRE(bench.Pointer(ui::PointerEventType::Up, bench.ArrowPoint(), input::MouseButton::Right));
    CHECK(canvas.ContextMenuOpen());
    CHECK(canvas.Selection().Count() == 1 && canvas.IsSelected(bench.folded));
    canvas.CloseContextMenu();

    // Low 상세에서는 핀처럼 노드다.
    editor::GraphViewTransform low = canvas.View();
    low.SetZoomAmount(ArrowLowDetailZoom);
    REQUIRE(low.Detail() == editor::GraphDetail::Low);
    canvas.SetView(low);
    REQUIRE(bench.Frame());
    hit = canvas.HitTestGraph(canvas.View().GraphToPanel(
        bench.Folded().GraphPosition() + bench.Folded().Layout().advancedArrow.Center()));
    CHECK(hit.kind == GraphHitKind::Node);
    CHECK(hit.node == bench.folded);
}

// 갤러리 자가 검사는 실제 포인터로 화살표 줄을 눌러 펼친 뒤 내려간 줄로 포인터를 옮겨 hover
// 바탕과 함께 캡처하고 되돌린다(캡처는 호스트처럼 한 프레임 그린 뒤 본다).
TEST(GraphView_GalleryPageChecksAdvancedArrow) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    bool sawAdvanced = false;
    bool expandedAtCapture = false;
    GraphAdvancedArrowState stateAtCapture = GraphAdvancedArrowState::Normal;
    usize hoverBacks = 0;
    editor::PanelSelfCheckContext context;
    context.capture = editor::PanelSelfCheckCapture::CreateLambda([&](StringView file) noexcept {
        if (!bench.Frame()) {
            return false;
        }

        if (file == "GalleryNodeGraphAdvanced.ppm") {
            sawAdvanced = true;
            expandedAtCapture = bench.Shown();
            stateAtCapture = bench.Folded().AdvancedArrowState();
            hoverBacks = bench.ArrowBacks(bench.Canvas().NodeStyle().advancedArrowHoverColor);
        }

        return true;
    });
    // 자가 검사는 표본 모델을 직접 본다(감싼 모델을 걷는다).
    REQUIRE(
        bench.Canvas().SetModel(SharedPtr<editor::GraphViewModel>(bench.page->Sample().Model())));
    REQUIRE(bench.Frame());
    CHECK(bench.page->SelfCheck(context));
    CHECK(sawAdvanced);
    CHECK(expandedAtCapture);
    CHECK(stateAtCapture == GraphAdvancedArrowState::Hovered);
    CHECK(hoverBacks == 1);
    REQUIRE(bench.Frame());
    CHECK(!bench.Shown());
    CHECK(bench.Folded().AdvancedArrowState() == GraphAdvancedArrowState::Normal);
}

// 공개 함수의 거짓 경우(화살표 없음·같은 상태·없는 노드·읽기 전용)는 문서와 undo를 바꾸지 않는다.
TEST(GraphView_CanvasSetAdvancedPinsShown) {
    ArrowBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = bench.Canvas();
    const bool undo = canvas.CanUndoEdit();
    CHECK(!canvas.SetAdvancedPinsShown(bench.plain, true));
    CHECK(!canvas.SetAdvancedPinsShown(bench.folded, false));
    CHECK(!canvas.SetAdvancedPinsShown(Guid{}, true));
    bench.model->readOnly = true;
    CHECK(!canvas.SetAdvancedPinsShown(bench.folded, true));
    CHECK(bench.model->executes == 0);
    CHECK(canvas.CanUndoEdit() == undo);
    REQUIRE(bench.Frame());
    CHECK(!bench.Shown());

    bench.model->readOnly = false;
    CHECK(canvas.SetAdvancedPinsShown(bench.folded, true));
    REQUIRE(bench.Frame());
    CHECK(bench.Shown());
    CHECK(bench.model->executes == 1);
}

} // namespace graph_canvas_advanced_arrow_tests_file
