#include "ToolElementsTestShaper.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 제자리 이름 편집 시험이다(Docs/Design/UiToolkit 26.8절 — UE SInlineEditableTextBlock): F2 진입·
// Enter 확정·초점 복원, 검사 오류(최대 길이·검사 콜백)에 머묾, 초점 잃음 확정·취소, Esc 취소,
// 읽기 전용, 선택된 항목 다시 누르기 지연(수동 시계)과 두 번 누르기·끌기·Ctrl 취소, 지연 0의 두 번
// 누르기 진입, 콜백 순서.

namespace rocks::ui {

namespace {

constexpr float InlineTestFontSize = 10.0f;
constexpr Vec2 InlineTestWindow{300, 60};
constexpr usize InlineTestMaximumLength = 8;
// 이름 칸의 높이다(한 줄, 여러 줄).
constexpr float InlineTestSlot = 24;
constexpr float InlineTestTallSlot = 42;

// 올라온 누름을 capture하는 행이다(ListView 행의 끌기·터치 누름과 같다).
class CapturingRow final : public Frame {
    ROCKS_UI_ELEMENT(CapturingRow, Frame)

public:
    using Frame::Frame;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        return {.handled = true, .capture = event.type == PointerEventType::Down};
    }
};

// 사건 기록이다(콜백 순서를 글자로 남긴다: E = 시작, X = 끝, C = 확정).
struct InlineBench {
    explicit InlineBench(Allocator& allocator) noexcept
        : allocator(allocator), app(allocator), events(allocator), committed(allocator) {
        app.SetClock(clock.Function());
    }

    Allocator& allocator;
    ManualClock clock;
    Application app;
    String events;
    String committed;
    TextCommitReason reason = TextCommitReason::Enter;
    bool selected = false;
    bool acceptCommit = true;
    SharedPtr<AnchorCanvas> canvas;
    SharedPtr<InlineEditableText> text;

    // 선택 질의를 묶으면(managed) 행이 선택을 관리하는 경우다.
    bool Make(bool managed, double delay = InlineEditDoubleSelectDelaySeconds,
              bool multiLine = false) noexcept {
        auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        if (!shaper || !made) {
            return false;
        }

        canvas = made.Value();
        auto inlineText = SharedPtr<InlineEditableText>::TryMake(allocator, allocator,
                                                                 shaper.Value(), Platform{});
        if (!inlineText) {
            return false;
        }

        text = inlineText.Value();
        InlineEditableText* target = text.Get();
        InlineEditableText::Args args{
            .text = "Cube",
            .fontSize = InlineTestFontSize,
            .multiLine = multiLine,
            .maximumLength = InlineTestMaximumLength,
            .doubleSelectDelay = delay,
            .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
                [](StringView value, Text& error) noexcept {
                    if (value != "bad") {
                        return true;
                    }

                    error = Text::FromValue("Name is not allowed");

                    return false;
                }),
            .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
                [this, target](StringView value, TextCommitReason why) noexcept {
                    (void)events.TryAppend("C");
                    (void)committed.TryAssign(value);
                    reason = why;
                    if (acceptCommit && why != TextCommitReason::Cleared) {
                        (void)target->SetText(value);
                    }
                }),
            .onEnterEditingMode =
                Delegate<void()>::CreateLambda([this]() noexcept { (void)events.TryAppend("E"); }),
            .onExitEditingMode =
                Delegate<void()>::CreateLambda([this]() noexcept { (void)events.TryAppend("X"); }),
        };
        if (managed) {
            args.isSelected =
                Delegate<bool()>::CreateLambda([this]() noexcept { return selected; });
        }

        if (!text->Initialize(Move(args)) ||
            !canvas->TryAddSlot(
                text, {.offset = {10, 10, 160, multiLine ? InlineTestTallSlot : InlineTestSlot},
                       .alignment = {}})) {
            return false;
        }

        app.SetRoot(canvas);
        Frame(0);
        return true;
    }

    void Frame(double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(InlineTestWindow, {}), 1);
    }

    Vec2 Center() const noexcept {
        const Geometry& geometry = text->GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    void Click(Vec2 at, uint8 clicks = 1) noexcept {
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = at, .clickCount = clicks});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = at});
    }

    void Type(StringView value) noexcept {
        for (char c : value) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(c)));
        }
    }

    void Key(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    }

    void ClearEvents() noexcept {
        events.Clear();
        committed.Clear();
    }
};

} // namespace

TEST(ToolElements_InlineEditableTextEntersWithF2AndCommitsOrStaysOnError) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(false));
    InlineEditableText& text = *bench.text;
    CHECK(text.SupportsKeyboardFocus());
    CHECK(!text.IsInEditMode());
    // 초점이 있을 때 F2로 시작하고, 상자가 초점을 받는다(전체 선택).
    REQUIRE(bench.app.SetFocus(0, text, FocusCause::Navigation));
    bench.Key(input::Key::F2);
    REQUIRE(text.IsInEditMode());
    CHECK(bench.events.View() == "E");
    CHECK(bench.app.GetFocus(0).Get() == &text.Box()->Editor());
    CHECK(text.Box()->Editor().SelectedText() == "Cube");
    // 검사 콜백 오류는 바로 보이고 Enter해도 머문다.
    bench.Type("bad");
    CHECK(text.Box()->HasError());
    bench.Key(input::Key::Enter);
    CHECK(text.IsInEditMode() && bench.events.View() == "E");
    // 최대 길이(8)를 넘어도 같다.
    text.Box()->Editor().SelectAllText();
    bench.Type("TooLongName");
    CHECK(text.Box()->HasError());
    CHECK(text.Box()->ErrorText().SourcePattern() ==
          "This text is too long. It uses {Count} characters of {Max} allowed.");
    bench.Key(input::Key::Enter);
    CHECK(text.IsInEditMode());
    // 고치면 오류가 사라지고 Enter는 끝 → 확정 순서이며 초점은 원래 자리로 돌아간다.
    text.Box()->Editor().SelectAllText();
    bench.Type("Sphere");
    CHECK(!text.Box()->HasError());
    bench.Key(input::Key::Enter);
    CHECK(!text.IsInEditMode());
    CHECK(bench.events.View() == "EXC");
    CHECK(bench.committed.View() == "Sphere" && bench.reason == TextCommitReason::Enter);
    CHECK(text.GetText() == "Sphere");
    CHECK(bench.app.GetFocus(0).Get() == &text);
    // 콜백이 SetText를 부르지 않으면(거절) 원래 글자가 남는다.
    bench.acceptCommit = false;
    bench.ClearEvents();
    bench.Key(input::Key::F2);
    text.Box()->Editor().SelectAllText();
    bench.Type("Cone");
    bench.Key(input::Key::Enter);
    CHECK(bench.committed.View() == "Cone" && text.GetText() == "Sphere");
    // 읽기 전용이면 시작하지 않는다.
    text.SetReadOnly(true);
    bench.Key(input::Key::F2);
    CHECK(!text.IsInEditMode());
    bench.app.Shutdown();
}

TEST(ToolElements_InlineEditableTextFocusLossCommitsOrCancelsAndEscapeReverts) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(false));
    InlineEditableText& text = *bench.text;
    // 초점 잃음: 검사가 통과하면 확정(FocusLost).
    REQUIRE(bench.app.SetFocus(0, text));
    bench.Key(input::Key::F2);
    text.Box()->Editor().SelectAllText();
    bench.Type("Light");
    REQUIRE(bench.app.SetFocus(0, {}));
    CHECK(!text.IsInEditMode());
    CHECK(bench.events.View() == "EXC");
    CHECK(bench.committed.View() == "Light" && bench.reason == TextCommitReason::FocusLost);
    CHECK(text.GetText() == "Light");
    // 초점 잃음에 검사가 실패하면 취소하고 원래 글자로 알린다.
    bench.ClearEvents();
    REQUIRE(bench.app.SetFocus(0, text));
    bench.Key(input::Key::F2);
    text.Box()->Editor().SelectAllText();
    bench.Type("bad");
    REQUIRE(bench.app.SetFocus(0, {}));
    CHECK(!text.IsInEditMode());
    CHECK(bench.committed.View() == "Light" && bench.reason == TextCommitReason::FocusLost);
    CHECK(text.Box()->Editor().GetText() == "Light");
    CHECK(!text.Box()->HasError());
    // 초점 잃음으로 끝나면 초점을 되돌리지 않는다(이미 다른 곳으로 옮겨 갔다).
    CHECK(!bench.app.GetFocus(0));
    // Esc는 되돌리고 원래 글자로 Cleared를 알린 뒤 초점을 돌려준다.
    bench.ClearEvents();
    REQUIRE(bench.app.SetFocus(0, text));
    bench.Key(input::Key::F2);
    text.Box()->Editor().SelectAllText();
    bench.Type("Camera");
    bench.Key(input::Key::Escape);
    CHECK(!text.IsInEditMode());
    CHECK(bench.events.View() == "EXC");
    CHECK(bench.committed.View() == "Light" && bench.reason == TextCommitReason::Cleared);
    CHECK(text.GetText() == "Light" && text.Box()->Editor().GetText() == "Light");
    CHECK(bench.app.GetFocus(0).Get() == &text);
    // 초점이 있을 때 누르면 바로 시작한다(선택 질의 없음).
    bench.Click(bench.Center());
    CHECK(text.IsInEditMode());
    bench.app.Shutdown();
}

TEST(ToolElements_InlineEditableTextDelaysEnterOnSelectedClickAndCancels) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(true));
    InlineEditableText& text = *bench.text;
    // 선택을 행이 관리하면 초점을 받지 않는다.
    CHECK(!text.SupportsKeyboardFocus());
    // 선택되지 않은 항목을 누르면 예약하지 않는다.
    bench.Click(bench.Center());
    CHECK(!text.HasPendingEnter());
    // 이미 선택된 항목을 누르면 0.5초 뒤 시작한다.
    bench.selected = true;
    bench.Click(bench.Center());
    CHECK(text.HasPendingEnter());
    bench.Frame(0.49);
    CHECK(!text.IsInEditMode());
    bench.Frame(0.02);
    CHECK(text.IsInEditMode() && !text.HasPendingEnter());
    CHECK(bench.app.GetFocus(0).Get() == &text.Box()->Editor());
    bench.Key(input::Key::Escape);
    CHECK(!text.IsInEditMode());
    // 그 사이 두 번 누르기는 취소한다(지연이 있으면 두 번 누르기로 시작하지 않는다).
    bench.Click(bench.Center());
    bench.Click(bench.Center(), 2);
    CHECK(!text.HasPendingEnter());
    bench.Frame(0.6);
    CHECK(!text.IsInEditMode());
    // 놓은 뒤 지나가는 이동은 예약을 그대로 둔다(끌기가 아니다).
    bench.Click(bench.Center());
    REQUIRE(text.HasPendingEnter());
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Move, .position = bench.Center() + Vec2{8, 0}}));
    CHECK(text.HasPendingEnter());
    bench.Frame(0.6);
    CHECK(text.IsInEditMode());
    bench.Key(input::Key::Escape);
    REQUIRE(!text.IsInEditMode());
    // 누른 채 끌기 시작(5 px 넘게 움직임)은 취소한다(UE OnDragOver).
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Down, .position = bench.Center()}));
    REQUIRE(text.HasPendingEnter());
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Move, .position = bench.Center() + Vec2{2, 0}}));
    CHECK(text.HasPendingEnter());
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Move, .position = bench.Center() + Vec2{8, 0}}));
    CHECK(!text.HasPendingEnter());
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Up, .position = bench.Center() + Vec2{8, 0}}));
    // 행이 다른 항목에 다시 묶이면 예약을 버린다(CancelPendingEnter).
    bench.Click(bench.Center());
    REQUIRE(text.HasPendingEnter());
    text.CancelPendingEnter();
    CHECK(!text.HasPendingEnter());
    bench.Frame(0.6);
    CHECK(!text.IsInEditMode());
    // Ctrl을 누른 채 누르면 예약하지 않는다(다중 선택 토글).
    (void)bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl));
    bench.Click(bench.Center());
    CHECK(!text.HasPendingEnter());
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    // 읽기 전용이면 예약하지 않는다. 직접 부른 EnterEditingMode도 시작하지 않는다.
    text.SetReadOnly(true);
    bench.Click(bench.Center());
    CHECK(!text.HasPendingEnter());
    text.EnterEditingMode();
    CHECK(!text.IsInEditMode());
    bench.app.Shutdown();
}

// 여러 줄 이름은 자리 전체를 쓰고, 고치는 동안의 상자는 한 줄 높이로 위에 붙는다.
TEST(ToolElements_InlineEditableTextMultiLine) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(true, InlineEditDoubleSelectDelaySeconds, true));
    InlineEditableText& text = *bench.text;
    const float top = text.GetGeometry().layout.Apply({}).y;
    CHECK(text.Label()->GetGeometry().size.y == InlineTestTallSlot);
    CHECK(text.Label()->GetGeometry().layout.Apply({}).y == top);

    text.EnterEditingMode();
    REQUIRE(text.IsInEditMode());
    bench.Frame(0);
    const float boxHeight = text.Box()->GetDesiredSize().y;
    REQUIRE(boxHeight < InlineTestTallSlot);
    CHECK(text.Box()->GetGeometry().size.y == boxHeight);
    CHECK(text.Box()->GetGeometry().layout.Apply({}).y == top);
    text.CancelEditMode();
    bench.app.Shutdown();
}

// 행이 누름을 capture해 이동이 글자에 오지 않아도 끌기를 안다(Docs/Design/UiToolkit 20.18절).
// 손가락으로 목록을 넘기거나 행을 끄는 중에 편집이 열리지 않는다.
TEST(ToolElements_InlineEditableTextSeesDragsTheRowCaptures) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(true));
    InlineEditableText& text = *bench.text;
    bench.selected = true;
    auto row = SharedPtr<CapturingRow>::TryMake(allocator, allocator);
    REQUIRE(row);
    bench.app.SetRoot({});
    REQUIRE(row.Value()->TryAddChild(bench.canvas));
    bench.app.SetRoot(row.Value());
    bench.Frame(0);
    const auto send = [&bench](PointerSource source, PointerEventType type, float dx) noexcept {
        return bench.app.RoutePointer({type, bench.Center() + Vec2{dx, 0}, 0, 0, source}).IsOk();
    };
    for (const PointerSource source : {PointerSource::Mouse, PointerSource::Touch}) {
        // 문턱 안 움직임은 두드리기다. 놓은 뒤 지연이 지나면 편집을 시작한다.
        REQUIRE(send(source, PointerEventType::Down, 0));
        CHECK(text.HasPendingEnter());
        REQUIRE(send(source, PointerEventType::Move, PointerDragThreshold - 1));
        CHECK(text.HasPendingEnter());
        REQUIRE(send(source, PointerEventType::Up, PointerDragThreshold - 1));
        bench.Frame(0.6);
        CHECK(text.IsInEditMode());
        bench.Key(input::Key::Escape);
        REQUIRE(!text.IsInEditMode());

        // 문턱을 넘으면 예약을 버린다.
        REQUIRE(send(source, PointerEventType::Down, 0));
        REQUIRE(text.HasPendingEnter());
        REQUIRE(send(source, PointerEventType::Move, PointerDragThreshold + 1));
        CHECK(!text.HasPendingEnter());
        REQUIRE(send(source, PointerEventType::Up, PointerDragThreshold + 1));
        bench.Frame(0.6);
        CHECK(!text.IsInEditMode());

        // 끊긴 누름도 예약을 버린다.
        REQUIRE(send(source, PointerEventType::Down, 0));
        REQUIRE(text.HasPendingEnter());
        REQUIRE(send(source, PointerEventType::Cancel, 0));
        CHECK(!text.HasPendingEnter());
    }

    bench.app.Shutdown();
}

TEST(ToolElements_InlineEditableTextWithoutDelayEntersOnDoubleClick) {
    SystemAllocator allocator;
    InlineBench bench(allocator);
    REQUIRE(bench.Make(true, 0.0));
    InlineEditableText& text = *bench.text;
    // 지연이 0이면 한 번 누르기로는 예약하지 않고, 선택된 항목의 두 번 누르기로 시작한다.
    bench.selected = true;
    bench.Click(bench.Center());
    CHECK(!text.HasPendingEnter() && !text.IsInEditMode());
    bench.selected = false;
    bench.Click(bench.Center(), 2);
    CHECK(!text.IsInEditMode());
    bench.selected = true;
    bench.Click(bench.Center(), 2);
    CHECK(text.IsInEditMode());
    // 직접 부른 끝내기는 확정 콜백 없이 끝낸다.
    bench.ClearEvents();
    text.ExitEditingMode();
    CHECK(!text.IsInEditMode() && bench.events.View() == "X");
    bench.app.Shutdown();
}

} // namespace rocks::ui
