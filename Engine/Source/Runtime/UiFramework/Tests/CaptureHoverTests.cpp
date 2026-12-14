#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>

// capture 중 들어옴·나감은 captor와 그 조상만 받는다(UE RoutePointerMoveEvent — Docs/Design/
// UiToolkit 20.12절, 47장 UP2a 기준값 CaptureOutside).

namespace rocks::ui {

namespace capture_hover_tests_file {

// 누름에서 capture를 잡고 들어옴·나감을 센다.
class HoverCounter final : public Frame {
    ROCKS_UI_ELEMENT(HoverCounter, Frame)

public:
    explicit HoverCounter(Allocator& allocator) noexcept : Frame(allocator) {
        SetDesiredSize({50, 50});
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        return {.handled = true, .capture = event.type == PointerEventType::Down};
    }

    void OnMouseEnter(uint32 user) noexcept override {
        Frame::OnMouseEnter(user);
        ++enters;
    }

    void OnMouseLeave(uint32 user) noexcept override {
        Frame::OnMouseLeave(user);
        ++leaves;
    }

    int enters = 0;
    int leaves = 0;
};

} // namespace capture_hover_tests_file

TEST(UiFramework_CaptureLimitsHoverToCaptorPath) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto captor = SharedPtr<capture_hover_tests_file::HoverCounter>::TryMake(allocator, allocator);
    auto other = SharedPtr<capture_hover_tests_file::HoverCounter>::TryMake(allocator, allocator);
    REQUIRE(row && captor && other);
    REQUIRE(row.Value()->TryAddChild(captor.Value()));
    REQUIRE(row.Value()->TryAddChild(other.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));

    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {25, 25}}));
    CHECK(captor.Value()->enters == 1);

    // captor 밖으로 나가면 captor는 나감을 받지만, 커서 아래 다른 요소는 들어옴을 받지 않는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {75, 25}}));
    CHECK(captor.Value()->leaves == 1);
    CHECK(other.Value()->enters == 0);
    CHECK(!app.IsHovered(*other.Value()));

    // 다시 captor 위로 오면 captor가 들어옴을 받는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    CHECK(captor.Value()->enters == 2);

    // 잡은 버튼의 뗌에서 capture가 풀리고(20.12절), 다음 이동에서 커서 아래 요소가 들어옴을 받는다.
    REQUIRE(app.RoutePointer({PointerEventType::Move, {75, 25}}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {75, 25}}));
    CHECK(other.Value()->enters == 0);
    REQUIRE(app.RoutePointer({PointerEventType::Move, {76, 25}}));
    CHECK(other.Value()->enters == 1);
}

} // namespace rocks::ui
