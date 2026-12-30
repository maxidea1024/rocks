#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>

// 재진입 중 입력 놓기 시험이다(Docs/Design/UiToolkit 6.1절 RF1): 초점 바뀜 콜백 안에서 부른
// ReleaseInputForSubtree는 버려지지 않고 바깥 초점 변경이 끝난 뒤 그 순간의 대상을 놓는다. 이미
// 놓인 대상은 다시 놓지 않는다.

namespace rocks::ui {

namespace {

constexpr Vec2 ReleaseTestSize{20, 10};

// 초점을 잃으면 지정한 부분 트리의 입력 놓기를 요청하는 요소다(탭을 바꾸는 콜백 흉내).
class ReleaseOnFocusLost final : public Frame {
    ROCKS_UI_ELEMENT(ReleaseOnFocusLost, Frame)

public:
    explicit ReleaseOnFocusLost(Allocator& allocator) noexcept : Frame(allocator) {
        SetDesiredSize(ReleaseTestSize);
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnFocusLost(uint32 user) noexcept override {
        Frame::OnFocusLost(user);
        ++lost;
        if (collapseOnFocusLost) {
            collapseOnFocusLost->SetVisibility(Visibility::Collapsed);
        }

        if (app && victim) {
            app->ReleaseInputForSubtree(*victim);
            // 재진입 중에는 바로 놓지 않는다(바깥이 끝날 때).
            releasedDuringCallback = !app->GetFocus(victimUser);
        }
    }

    // 누르면 capture를 잡는다.
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type == PointerEventType::Down) {
            return {.handled = true, .capture = true};
        }

        return {.handled = true};
    }

    // capture를 잃으면 지정한 부분 트리의 입력 놓기를 요청한다.
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override {
        Frame::OnPointerCaptureLost(source, user, pointer);
        ++captureLost;
        if (app && victim && releaseOnCaptureLost) {
            app->ReleaseInputForSubtree(*victim);
        }
    }

    Application* app = nullptr;
    Element* victim = nullptr;
    uint32 victimUser = 0;
    uint32 lost = 0;
    uint32 captureLost = 0;
    bool releasedDuringCallback = false;
    bool releaseOnCaptureLost = false;
    // 초점을 잃을 때 victim 대신 이것을 숨기고 victim을 놓으라고 한다(대상 없는 정리 시험).
    Element* collapseOnFocusLost = nullptr;
};

struct ReleaseBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<HorizontalStack> root;
    SharedPtr<ReleaseOnFocusLost> probes[4];

    bool Build() noexcept {
        auto made = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        root = made.Value();
        for (SharedPtr<ReleaseOnFocusLost>& probe : probes) {
            auto element = SharedPtr<ReleaseOnFocusLost>::TryMake(allocator, allocator);
            if (!element || !root->TryAddSlot(element.Value(), {})) {
                return false;
            }

            probe = element.Value();
            probe->app = &app;
        }

        app.SetRoot(root);
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({100, 100}, {}), 1));
    }

    // index번 요소 가운데 창 좌표다(가로로 놓였다).
    static Vec2 At(usize index) noexcept {
        return {ReleaseTestSize.x * (static_cast<float>(index) + 0.5f), ReleaseTestSize.y * 0.5f};
    }

    ~ReleaseBench() noexcept {
        app.Shutdown();
    }
};

} // namespace

TEST(UiFramework_ReleaseInputForSubtreeDefersDuringFocusChange) {
    SystemAllocator allocator;
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto first = SharedPtr<ReleaseOnFocusLost>::TryMake(allocator, allocator);
    auto second = SharedPtr<ReleaseOnFocusLost>::TryMake(allocator, allocator);
    auto third = SharedPtr<ReleaseOnFocusLost>::TryMake(allocator, allocator);
    REQUIRE(root && first && second && third);
    REQUIRE(root.Value()->TryAddChild(first.Value()));
    REQUIRE(root.Value()->TryAddChild(second.Value()));
    REQUIRE(root.Value()->TryAddChild(third.Value()));
    Application app(allocator);
    app.SetRoot(root.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({100, 100}, {}), 1));

    // 사용자 0은 first, 사용자 1은 second에 초점이 있다. first가 초점을 잃으면 second를 놓으라고
    // 한다.
    first.Value()->app = &app;
    first.Value()->victim = second.Value().Get();
    first.Value()->victimUser = 1;
    REQUIRE(app.SetFocus(0, first.Value()));
    REQUIRE(app.SetFocus(1, second.Value()));
    REQUIRE(app.SetFocus(0, third.Value()));
    CHECK(first.Value()->lost == 1 && !first.Value()->releasedDuringCallback);
    CHECK(!app.GetFocus(1) && second.Value()->lost == 1);
    CHECK(app.GetFocus(0).Get() == third.Value().Get());

    // 모두 놓는 중(입력 끊김)에 미룬 요청은, 그 대상이 이미 놓였으면 다시 놓지 않는다(초점 잃음은
    // 한 번).
    REQUIRE(app.SetFocus(1, second.Value()));
    third.Value()->app = &app;
    third.Value()->victim = second.Value().Get();
    third.Value()->victimUser = 1;
    app.ResetInput();
    CHECK(!app.GetFocus(0) && !app.GetFocus(1) && second.Value()->lost == 2);
    app.Shutdown();
}

// capture 정리 콜백(포인터 취소) 안의 요청은 바깥 취소가 끝난 뒤 그 순간 capture를 쥔 대상을
// 놓는다.
TEST(UiFramework_ReleaseInputForSubtreeDefersDuringCaptureCancel) {
    ReleaseBench bench;
    REQUIRE(bench.Build());
    ReleaseOnFocusLost& first = *bench.probes[0];
    ReleaseOnFocusLost& second = *bench.probes[1];
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, ReleaseBench::At(0)}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Down,
                                    .position = ReleaseBench::At(1),
                                    .pointerId = 1,
                                    .source = PointerSource::Touch}));
    REQUIRE(bench.app.HasPointerCapture(PointerSource::Mouse, 0, 0));
    REQUIRE(bench.app.HasPointerCapture(PointerSource::Touch, 0, 1));
    first.victim = &second;
    first.releaseOnCaptureLost = true;
    bench.app.CancelPointers(PointerSource::Mouse);
    CHECK(first.captureLost == 1 && second.captureLost == 1);
    CHECK(!bench.app.HasPointerCapture(PointerSource::Mouse, 0, 0));
    CHECK(!bench.app.HasPointerCapture(PointerSource::Touch, 0, 1));
}

// 재진입 요청은 대상 없는 정리도 예약한다 — 콜백이 숨긴(초점 경로가 끊긴) 대상도 바깥이 끝날 때
// 놓는다(재진입 아닌 ReleaseInputForSubtree와 같은 결과).
TEST(UiFramework_ReleaseInputForSubtreeDeferredAlsoSweepsInactiveTargets) {
    ReleaseBench bench;
    REQUIRE(bench.Build());
    ReleaseOnFocusLost& first = *bench.probes[0];
    ReleaseOnFocusLost& second = *bench.probes[1];
    ReleaseOnFocusLost& third = *bench.probes[2];
    REQUIRE(bench.app.SetFocus(0, bench.probes[0]));
    REQUIRE(bench.app.SetFocus(1, bench.probes[1]));
    // first가 초점을 잃으면 second를 숨기고 넷째(초점 없음)를 놓으라고 한다.
    first.collapseOnFocusLost = &second;
    first.victim = bench.probes[3].Get();
    first.victimUser = 2;
    REQUIRE(bench.app.SetFocus(0, bench.probes[2]));
    CHECK(!bench.app.GetFocus(1) && second.lost == 1);
    CHECK(bench.app.GetFocus(0).Get() == &third);
}

// 미룬 놓기를 처리하다 그 콜백이 다시 요청해도(연쇄) 같은 처리에서 끝까지 놓는다.
TEST(UiFramework_ReleaseInputForSubtreeDrainsChainedRequests) {
    ReleaseBench bench;
    REQUIRE(bench.Build());
    ReleaseOnFocusLost& first = *bench.probes[0];
    ReleaseOnFocusLost& second = *bench.probes[1];
    ReleaseOnFocusLost& third = *bench.probes[2];
    REQUIRE(bench.app.SetFocus(1, bench.probes[1]));
    REQUIRE(bench.app.SetFocus(2, bench.probes[2]));
    REQUIRE(bench.app.SetFocus(0, bench.probes[0]));
    first.victim = &second;
    first.victimUser = 1;
    second.victim = &third;
    second.victimUser = 2;
    REQUIRE(bench.app.SetFocus(0, bench.probes[3]));
    CHECK(!bench.app.GetFocus(1) && !bench.app.GetFocus(2));
    CHECK(first.lost == 1 && second.lost == 1 && third.lost == 1);
    CHECK(bench.app.GetFocus(0).Get() == bench.probes[3].Get());
}

} // namespace rocks::ui
