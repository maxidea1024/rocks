#include "BasicsBench.h"

#include <TestSupport/Test.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/InertialScroll.h>

// 목록의 오른쪽 단추 끌기 스크롤 시험이다(Docs/Design/UiToolkit 38.8절 — UE STableViewBase): 문턱,
// 바깥 패널이 받는 놓음(문맥 메뉴), 다른 단추, 넘치지 않는 목록, 놓은 뒤 미끄러짐과 멈춤, 끄기.

namespace rocks::ui {

namespace {

constexpr float DragRowHeight = 20;
constexpr float DragPressY = 80;
constexpr double DragFrameSeconds = 1.0 / 60.0;

class DragScrollSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return rows;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<Frame>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(row.Value())
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }

    uint32 rows = 100;
};

// 목록을 감싸고 올라온 오른쪽 놓음을 세는 패널이다(문맥 메뉴를 여는 자리).
class DragScrollPanel final : public Frame {
    ROCKS_UI_ELEMENT(DragScrollPanel, Frame)

public:
    explicit DragScrollPanel(Allocator& allocator) noexcept : Frame(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type == PointerEventType::Up && event.button == input::MouseButton::Right) {
            ++rightReleases;
        }

        return Frame::OnPointerEvent(event);
    }

    uint32 rightReleases = 0;
};

struct DragScrollBench {
    BasicsBench base;
    DragScrollSource source;
    SharedPtr<DragScrollPanel> panel;
    SharedPtr<ListView> list;

    bool Build(uint32 rows) noexcept {
        source.rows = rows;
        auto madeList = SharedPtr<ListView>::TryMake(base.allocator, base.allocator, source);
        auto madePanel = SharedPtr<DragScrollPanel>::TryMake(base.allocator, base.allocator);
        if (!madeList || !madePanel || !madeList.Value()->SetRowHeight(DragRowHeight) ||
            !madePanel.Value()->Construct({.content = madeList.Value()})) {
            return false;
        }

        list = madeList.Value();
        panel = madePanel.Value();
        return base.Make(panel) && base.Frame();
    }

    bool Send(PointerEventType type, float y,
              input::MouseButton button = input::MouseButton::Right) noexcept {
        return static_cast<bool>(
            base.app.RoutePointer({.type = type, .position = {50, y}, .button = button}));
    }

    // 누르고 위로 distance만큼 두 프레임에 나눠 끈다.
    bool DragUp(float distance) noexcept {
        return Send(PointerEventType::Down, DragPressY) &&
               Send(PointerEventType::Move, DragPressY) &&
               Send(PointerEventType::Move, DragPressY - distance * 0.5f) &&
               base.Frame(DragFrameSeconds) &&
               Send(PointerEventType::Move, DragPressY - distance) && base.Frame(DragFrameSeconds);
    }
};

} // namespace

TEST(UiFramework_ListViewRightDragScrollsAndKeepsTheContextMenuClosed) {
    DragScrollBench bench;
    REQUIRE(bench.Build(100));
    REQUIRE(bench.DragUp(40));
    CHECK(bench.list->IsRightDragScrolling());
    CHECK(bench.list->ScrollOffset() == 40);
    // 끄는 동안 왼쪽 단추는 목록이 먹고 끌기는 이어진다.
    REQUIRE(bench.Send(PointerEventType::Down, 40, input::MouseButton::Left));
    REQUIRE(bench.Send(PointerEventType::Up, 40, input::MouseButton::Left));
    CHECK(bench.list->IsRightDragScrolling());
    REQUIRE(bench.Send(PointerEventType::Up, 40));
    CHECK(!bench.list->IsRightDragScrolling());
    CHECK(bench.panel->rightReleases == 0);
}

TEST(UiFramework_ListViewShortRightPressStaysAClick) {
    DragScrollBench bench;
    REQUIRE(bench.Build(100));
    REQUIRE(bench.DragUp(2));
    CHECK(!bench.list->IsRightDragScrolling() && bench.list->ScrollOffset() == 0);
    REQUIRE(bench.Send(PointerEventType::Up, DragPressY - 2));
    CHECK(bench.panel->rightReleases == 1);

    // 꺼진 목록은 끌리지 않고 놓음이 바깥으로 간다.
    bench.list->SetRightDragScrolling(false);
    REQUIRE(bench.DragUp(40));
    CHECK(bench.list->ScrollOffset() == 0);
    REQUIRE(bench.Send(PointerEventType::Up, 40));
    CHECK(bench.panel->rightReleases == 2);

    // 넘치지 않는 목록도 같다.
    DragScrollBench small;
    REQUIRE(small.Build(2));
    REQUIRE(small.DragUp(40));
    CHECK(!small.list->IsRightDragScrolling());
    REQUIRE(small.Send(PointerEventType::Up, 40));
    CHECK(small.panel->rightReleases == 1);
}

TEST(UiFramework_ListViewGlidesAfterARightDragUntilPressed) {
    DragScrollBench bench;
    REQUIRE(bench.Build(100));
    REQUIRE(bench.DragUp(40));
    REQUIRE(bench.Send(PointerEventType::Up, 40));
    const double released = bench.list->ScrollOffset();
    REQUIRE(bench.base.Frame(DragFrameSeconds));
    const double gliding = bench.list->ScrollOffset();
    CHECK(gliding > released);
    // 누르면 멈춘다.
    REQUIRE(bench.Send(PointerEventType::Down, 40, input::MouseButton::Left));
    REQUIRE(bench.Send(PointerEventType::Up, 40, input::MouseButton::Left));
    REQUIRE(bench.base.Frame(DragFrameSeconds));
    CHECK(bench.list->ScrollOffset() == gliding);

    // 손을 세운 채 0.1초 넘게 있다가 놓으면 미끄러지지 않는다.
    REQUIRE(bench.DragUp(40));
    for (uint32 frame = 0; frame < 12; ++frame) {
        REQUIRE(bench.base.Frame(DragFrameSeconds));
    }

    REQUIRE(bench.Send(PointerEventType::Up, 40));
    const double still = bench.list->ScrollOffset();
    REQUIRE(bench.base.Frame(DragFrameSeconds));
    CHECK(bench.list->ScrollOffset() == still);
}

TEST(UiFramework_InertialScrollSlowsDownToAStop) {
    SystemAllocator allocator;
    InertialScroll glide(allocator);
    CHECK(!glide.IsMoving() && glide.Advance(DragFrameSeconds) == 0);
    glide.AddSample(10, DragFrameSeconds);
    CHECK(!glide.IsMoving());
    glide.AddSample(10, DragFrameSeconds);
    REQUIRE(glide.IsMoving());
    float last = glide.Advance(DragFrameSeconds);
    CHECK(last > 0);
    uint32 frames = 0;
    while (glide.IsMoving() && frames < 600) {
        const float step = glide.Advance(DragFrameSeconds);
        CHECK(step <= last);
        last = step;
        ++frames;
    }

    CHECK(!glide.IsMoving());
    glide.AddSample(-10, DragFrameSeconds);
    glide.AddSample(-10, DragFrameSeconds);
    CHECK(glide.Advance(DragFrameSeconds) < 0);
    glide.Stop();
    CHECK(!glide.IsMoving() && glide.Advance(DragFrameSeconds) == 0);
}

} // namespace rocks::ui
