#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Input/InputEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 합성 포인터 이동이다(Docs/Design/UiToolkit 20.14절 — UE FSlateUser::SynthesizeCursorMoveIfNeeded,
// 47장 UP2b 기준값 FrameVisibility·FrameDuringCapture). 커서가 가만히 있어도 hit grid가 바뀌면 다음
// 프레임에 hover를 고친다.

namespace rocks::ui {

namespace pointer_synthesis_tests_file {

// 들어옴·나감·이동을 센다. captures면 누름에서 capture를 잡는다.
class MoveCounter final : public Frame {
    ROCKS_UI_ELEMENT(MoveCounter, Frame)

public:
    explicit MoveCounter(Allocator& allocator, bool captures = false) noexcept
        : Frame(allocator), captures_(captures) {
        SetDesiredSize({50, 50});
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type == PointerEventType::Move) {
            ++moves;
        }

        return {.handled = true, .capture = captures_ && event.type == PointerEventType::Down};
    }

    void OnMouseEnter(uint32 user) noexcept override {
        Frame::OnMouseEnter(user);
        ++enters;
        // 통지 안에서 입력을 끊는다(합성 이동 재진입 시험).
        if (resetOnEnter) {
            resetOnEnter->ResetInput();
        }
    }

    void OnMouseLeave(uint32 user) noexcept override {
        Frame::OnMouseLeave(user);
        ++leaves;
    }

    int enters = 0;
    int leaves = 0;
    int moves = 0;
    Application* resetOnEnter = nullptr;

private:
    bool captures_;
};

constexpr double NoWait = 0;
constexpr uint32 SecondUser = 1;

} // namespace pointer_synthesis_tests_file

// 앞 칸을 접으면 뒤 칸이 커서 아래로 온다. 다음 프레임 합성 이동이 나감·들어옴·이동을 보내고,
// grid가 그대로인 프레임에는 보내지 않는다.
TEST(UiFramework_PointerSynthesisFollowsHitGridChange) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    CHECK(first.Value()->enters == 1);

    // grid가 그대로면 보낼 것이 없다(UE는 깨어 있는 프레임마다 보낸다 — 의도한 차이).
    auto none = app.SynthesizePointerMoves();
    REQUIRE(none);
    CHECK(!none.Value());
    CHECK(first.Value()->moves == 1);

    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    // 바뀐 grid를 그린 뒤 앱이 잠들지 않는다.
    CHECK(app.SecondsUntilNextTimer() == pointer_synthesis_tests_file::NoWait);
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(sent.Value());
    CHECK(first.Value()->leaves == 1);
    CHECK(second.Value()->enters == 1);
    CHECK(second.Value()->moves == 1);
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);

    auto again = app.SynthesizePointerMoves();
    REQUIRE(again);
    CHECK(!again.Value());
    CHECK(second.Value()->moves == 1);
}

// 입력 끊김(Cancel)은 기억을 지운다. 그 뒤 UI가 바뀌어도 다음 실제 사건까지 합성하지 않는다.
TEST(UiFramework_PointerSynthesisForgetsCancelledPointer) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    REQUIRE(app.RoutePointer({PointerEventType::Cancel, {25, 25}}));

    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(!sent.Value());
    CHECK(second.Value()->enters == 0);
}

// capture 중 합성 이동은 captor에 이동을 보내지 않고 hover만 captor 경로로 고친다. capture가 풀리면
// 다음 합성 이동이 커서 아래 경로를 다시 구한다(UE 기준값 FrameDuringCapture).
TEST(UiFramework_PointerSynthesisSkipsCaptorAndRefreshesAfterRelease) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator, true);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    // 처음엔 접혀 있다가 앞에 나타나는 빈 칸이다.
    auto spacer = SharedPtr<Frame>::TryMake(allocator, allocator);
    REQUIRE(row && first && second && spacer);
    spacer.Value()->SetDesiredSize({50, 50});
    spacer.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(row.Value()->TryAddChild(spacer.Value()));
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {75, 25}}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {25, 25}}));
    const int captorMoves = first.Value()->moves;

    // 빈 칸이 나타나 앞 칸이 커서 아래에서 비켰다 — captor는 나감만 받는다.
    spacer.Value()->SetVisibility(Visibility::Visible);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.SynthesizePointerMoves());
    CHECK(first.Value()->leaves == 1);
    CHECK(first.Value()->moves == captorMoves);

    // 떼면 capture가 풀린다. grid는 그대로여도 다음 합성 이동이 hover를 다시 구한다.
    REQUIRE(app.RoutePointer({PointerEventType::Up, {25, 25}}));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(sent.Value());
    CHECK(app.IsHovered(*spacer.Value()));
    CHECK(first.Value()->leaves == 1);
}

// grid는 그대로이고 그리기만 바뀌어도 합성한다(자기 Move 처리기에서 안쪽 hit test로 hover를 정하는
// 요소 — 20.14절). 합성 이동이 부른 다시 그리기로는 다시 합성하지 않는다.
TEST(UiFramework_PointerSynthesisFollowsPaintOnlyChange) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);

    first.Value()->InvalidatePaint();
    CHECK(app.SecondsUntilNextTimer() == pointer_synthesis_tests_file::NoWait);
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(sent.Value());
    CHECK(first.Value()->moves == 2);
    CHECK(first.Value()->enters == 1);

    auto again = app.SynthesizePointerMoves();
    REQUIRE(again);
    CHECK(!again.Value());
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);
    // 합성 뒤 그리기로 쉼에 돌아온다(그리기 자체가 판을 올리지 않는다 — UP2c 리뷰 L6).
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);
}

// 창이 포인터를 잃으면(PointerCaptureLost) capture만 풀고 기억은 다시 구함으로 남는다 — 커서가
// 창 안에 남았으면 다음 합성 이동이 captor 경로로 줄였던 hover를 고친다(20.14절, UP2c 리뷰 L5).
TEST(UiFramework_PointerSynthesisRefreshesAfterCaptureLost) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator, true);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    InputAdapter adapter(app);
    REQUIRE(adapter.Route(input::InputEvent::MouseMove(25, 25)));
    REQUIRE(adapter.Route(input::InputEvent::MouseDown(input::MouseButton::Left, 25, 25)));
    REQUIRE(adapter.Route(input::InputEvent::MouseMove(75, 25)));
    CHECK(second.Value()->enters == 0);

    REQUIRE(adapter.Route(input::InputEvent::CaptureLost()));
    CHECK(app.SecondsUntilNextTimer() == pointer_synthesis_tests_file::NoWait);
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(sent.Value());
    CHECK(second.Value()->enters == 1);
}

// 커서가 창을 떠나면(MouseLeave — 어댑터가 ClearHover·ForgetPointer를 부른다) 창 밖 커서로 합성하지
// 않는다. Win32는 capture가 없으면 창 밖 이동을 보내지 않는다(20.14절).
TEST(UiFramework_PointerSynthesisForgetsPointerThatLeftWindow) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    app.ClearHover(0);
    app.ForgetPointer(0);
    CHECK(first.Value()->leaves == 1);

    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(!sent.Value());
    CHECK(second.Value()->enters == 0);
}

// 입력 끊김(ResetInput — 모달로 막힌 창 등)은 모든 기억을 지운다.
TEST(UiFramework_PointerSynthesisForgetsOnResetInput) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    app.ResetInput();

    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(!sent.Value());
    CHECK(second.Value()->enters == 0);
}

// 범위(RoutePointerWithin의 scope)가 사라진 기억은 지우고 보내지 않는다. 그 뒤 앱은 다시 잠든다.
TEST(UiFramework_PointerSynthesisDropsExpiredScope) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto panel = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto inner =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && panel && inner);
    REQUIRE(panel.Value()->TryAddChild(inner.Value()));
    REQUIRE(row.Value()->TryAddChild(panel.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointerWithin({PointerEventType::Move, {25, 25}}, panel.Value()));
    CHECK(inner.Value()->enters == 1);

    REQUIRE(row.Value()->RemoveChild(*panel.Value()));
    panel.Value().Reset();
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(!sent.Value());
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);
}

// 통지 안에서 입력을 끊어도(들어옴 처리기의 ResetInput) 합성이 안전하게 끝나고 기억이 남지 않는다.
TEST(UiFramework_PointerSynthesisSurvivesResetDuringNotification) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    REQUIRE(app.RoutePointer(
        {PointerEventType::Move, {25, 25}, 0, pointer_synthesis_tests_file::SecondUser}));
    second.Value()->resetOnEnter = &app;

    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(second.Value()->enters == 1);
    CHECK(app.SecondsUntilNextTimer() != pointer_synthesis_tests_file::NoWait);
}

// 사용자마다 자기 자리로 합성한다.
TEST(UiFramework_PointerSynthesisPerUser) {
    SystemAllocator allocator;
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto first =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    auto second =
        SharedPtr<pointer_synthesis_tests_file::MoveCounter>::TryMake(allocator, allocator);
    REQUIRE(row && first && second);
    REQUIRE(row.Value()->TryAddChild(first.Value()));
    REQUIRE(row.Value()->TryAddChild(second.Value()));
    Application app(allocator);
    app.SetRoot(row.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {25, 25}}));
    REQUIRE(app.RoutePointer(
        {PointerEventType::Move, {75, 25}, 0, pointer_synthesis_tests_file::SecondUser}));
    CHECK(second.Value()->enters == 1);

    // 앞 칸을 접으면 사용자 0은 뒤 칸 위로 오고, 사용자 1 자리에는 아무것도 없다.
    first.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({200, 50}, {}), 1));
    auto sent = app.SynthesizePointerMoves();
    REQUIRE(sent);
    CHECK(sent.Value());
    CHECK(first.Value()->leaves == 1);
    CHECK(second.Value()->enters == 2);
    CHECK(second.Value()->leaves == 1);
    CHECK(app.IsHovered(*second.Value(), 0));
    CHECK(!app.IsHovered(*second.Value(), pointer_synthesis_tests_file::SecondUser));
}

} // namespace rocks::ui
