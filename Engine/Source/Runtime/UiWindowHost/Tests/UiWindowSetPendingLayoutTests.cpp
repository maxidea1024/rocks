#include "UiWindowSetTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>

// 배치하는 중에 다시 생긴 측정 요청이 있으면 창이 오래 쉬지 않는 시험이다(Docs/Design/UiToolkit
// 33.29절). OS 창 대신 가짜 창을 쓰고, 기다리지 않고 대기 시간만 본다.
namespace rocks::ui {

namespace window_pending_layout_tests_file {

using namespace window_set_test;

namespace {

// 한 프레임으로 줄인 대기 시간의 상한이다.
constexpr uint32 FrameWaitMilliseconds = 16;

// 시킨 때에만 배치하면서 다시 재기를 요청하는 내용이다.
class RequestingContent final : public Element {
public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {10, 10};
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        if (requests != 0) {
            --requests;
            InvalidateLayout();
        }

        return Result<void>::Success();
    }

    uint32 requests = 0;
};

} // namespace

TEST(UiWindowHost_LayoutRequestedWhileArrangingWakesTheLoop) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto content = SharedPtr<RequestingContent>::TryMake(allocator, allocator);
    auto native =
        UniquePtr<FakeModalWindow>::TryMake(allocator, allocator, platform::WindowFrame::System);
    REQUIRE(content && native);
    FakeModalWindow* window = native.Value().Get();
    window->width = ModalFakeWidth;
    window->height = ModalFakeHeight;
    REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.Value(),
                        Invariant("Pending")));
    REQUIRE(windows.Step());
    CHECK(windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);

    content.Value()->requests = 1;
    content.Value()->InvalidateArrangement();
    REQUIRE(windows.Step());
    CHECK(content.Value()->requests == 0);
    CHECK(windows.IdleWaitMilliseconds() == FrameWaitMilliseconds);
    // 크기가 0인 창은 배치하지 않는다. 요청이 남아 있어도 프레임을 돌리지 않는다.
    window->width = 0;
    CHECK(windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);
    window->width = ModalFakeWidth;
    REQUIRE(windows.Step());
    CHECK(windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);
}

} // namespace window_pending_layout_tests_file

} // namespace rocks::ui
