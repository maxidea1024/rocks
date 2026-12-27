#include "GraphCanvasTestBench.h"

#include <NodeGraph/GraphCommand.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/SizeBox.h>

// 캔버스가 여는 호스트 팝업의 시험이다(Docs/Design/NodeGraph 11.4.7절 GD-V145).
namespace graph_canvas_popup_tests_file {

using namespace rocks;
using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::test::CanvasBench;

namespace {

constexpr Vec2 PopupSize{120, 80};
constexpr Vec2 PopupPoint{40, 40};

struct PopupBench {
    PopupBench() noexcept {
        ok = bench.Make();
    }

    SharedPtr<ui::Element> Content() noexcept {
        auto box = SharedPtr<ui::SizeBox>::TryMake(bench.env.allocator, bench.env.allocator);
        return box && box.Value()->SetSizeRange(PopupSize, PopupSize)
                   ? SharedPtr<ui::Element>(box.Value())
                   : SharedPtr<ui::Element>{};
    }

    bool Open() noexcept {
        return bench.canvas->OpenPopup(
                   PopupPoint, Content(),
                   Delegate<void()>::CreateLambda([this]() noexcept { ++closed; })) &&
               bench.Paint();
    }

    CanvasBench bench;
    uint32 closed = 0;
    bool ok = false;
};

} // namespace

// 모델이 바뀌어도 열린 채이고, 그래프가 바뀌거나 바깥을 누르면 닫힌다. 닫힘은 한 번 알린다.
TEST(GraphView_CanvasPopup) {
    PopupBench popup;
    REQUIRE(popup.ok);
    GraphCanvas& canvas = *popup.bench.canvas;
    CHECK(!canvas.PopupOpen() && canvas.OpenedPopup() == nullptr);
    CHECK(canvas.OpenPopup(PopupPoint, {}, {}).Error() == ErrorCode::InvalidArgument);

    REQUIRE(popup.Open());
    CHECK(canvas.PopupOpen() && canvas.OpenedPopup() != nullptr);
    GraphCommandList commands(popup.bench.env.allocator);
    REQUIRE(commands.RemoveNodes(SampleMain, Span<const Guid>(&SampleParamA, 1)));
    REQUIRE(popup.bench.model->Execute(commands, Text(Invariant("Remove"))).IsSuccess());
    REQUIRE(popup.bench.Paint());
    CHECK(canvas.PopupOpen() && popup.closed == 0);

    canvas.ClosePopup();
    CHECK(!canvas.PopupOpen() && popup.closed == 1);
    canvas.ClosePopup();
    CHECK(popup.closed == 1);

    // 열린 것이 있으면 먼저 닫는다.
    REQUIRE(popup.Open() && popup.Open());
    CHECK(canvas.PopupOpen() && popup.closed == 2);
    REQUIRE(canvas.SetGraph(SampleCollapsed));
    CHECK(!canvas.PopupOpen() && popup.closed == 3);

    REQUIRE(popup.Open());
    const Vec2 outside{760, 560};
    REQUIRE(popup.bench.Pointer(ui::PointerEventType::Down, outside, input::MouseButton::Left) &&
            popup.bench.Pointer(ui::PointerEventType::Up, outside, input::MouseButton::Left));
    CHECK(!canvas.PopupOpen() && popup.closed == 4);

    REQUIRE(popup.Open() && canvas.SetModel({}));
    CHECK(!canvas.PopupOpen() && popup.closed == 5);
    CHECK(canvas.OpenPopup(PopupPoint, popup.Content(), {}).Error() == ErrorCode::NotReady);
}

} // namespace graph_canvas_popup_tests_file
