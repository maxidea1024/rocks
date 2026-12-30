#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Inputs/TransformInputBox.h>
#include <ToolElements/Inputs/TransformRowText.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Tests/BasicsBench.h>

// 변환 입력 시험이다(Docs/Design/UiToolkit 34.3·34.4절 — UE ComponentTransformDetails·
// SResetToDefaultPropertyEditor): 클립보드 글자 형식, 되돌리기 버튼 보임, 배율 잠금(글자 확정 비율·
// 끌기 시작 비율·0 근처), 섞인 값 되돌리기, 기본값 복원, Copy·Paste, Transform 편의 정규화.

namespace rocks::ui {

namespace {

constexpr float TransformTestFontSize = 10.0f;
constexpr Vec2 TransformTestView{640, 120};

// 시험 클립보드다(Platform 함수 포인터가 읽고 쓴다).
char g_clipboard[256] = {};
usize g_clipboardSize = 0;

Result<void> WriteTestClipboard(StringView text) noexcept {
    if (text.ByteCount() > sizeof(g_clipboard)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize i = 0; i < text.ByteCount(); ++i) {
        g_clipboard[i] = text.Data()[i];
    }

    g_clipboardSize = text.ByteCount();
    return Result<void>::Success();
}

Result<void> ReadTestClipboard(String& output) noexcept {
    return output.TryAssign(StringView(g_clipboard, g_clipboardSize));
}

constexpr Platform TestPlatform{.readClipboardText = &ReadTestClipboard,
                                .writeClipboardText = &WriteTestClipboard};

struct TransformBench {
    explicit TransformBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(const SharedPtr<Element>& root) noexcept {
        app.SetRoot(root);
        return Layout();
    }

    Result<void> Layout() noexcept {
        return app.UpdatePaintCache(Geometry::Root(TransformTestView, {}), 1).IsOk()
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    void TypeAndEnter(VectorInputBox& box, uint32 component, StringView text) noexcept {
        EditableText& editor = box.Entry(component)->TextBox()->Editor();
        (void)app.SetFocus(0, SharedPtr<Element>{});
        (void)app.SetFocus(0, editor, FocusCause::Pointer);
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = element.GetGeometry().render.Apply(element.GetGeometry().size * 0.5f);
        return app.RoutePointer({PointerEventType::Down, at}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, at}).IsOk();
    }

    Application app;
};

bool TransformNear(double a, double b) noexcept {
    return math::Abs(a - b) <= 1.0e-6;
}

} // namespace

TEST(ToolElements_TransformRowTextRoundTripsUnrealFormat) {
    SystemAllocator allocator;
    String text(allocator);
    const Optional<double> location[TransformComponentCount] = {1.0, 2.5, -3.0};
    REQUIRE(FormatTransformRow(TransformRow::Location, location, text));
    CHECK(text.View() == "X=1.000 Y=2.500 Z=-3.000");
    text.Clear();
    // 회전은 Roll·Pitch·Yaw 성분을 P·Y·R 순서로 쓴다(UE FRotator::ToString %f).
    const Optional<double> rotation[TransformComponentCount] = {30.0, 10.0, 90.0};
    REQUIRE(FormatTransformRow(TransformRow::Rotation, rotation, text));
    CHECK(text.View() == "P=10.000000 Y=90.000000 R=30.000000");
    double parsed[TransformComponentCount] = {};
    REQUIRE(ParseTransformRow(TransformRow::Rotation, text.View(), parsed));
    CHECK(parsed[0] == 30.0 && parsed[1] == 10.0 && parsed[2] == 90.0);
    // 키 순서와 무관하고, 빠지면 실패한다(UE InitFromString).
    REQUIRE(ParseTransformRow(TransformRow::Scale, "Z=3 X=1 Y=2", parsed));
    CHECK(parsed[0] == 1.0 && parsed[1] == 2.0 && parsed[2] == 3.0);
    CHECK(!ParseTransformRow(TransformRow::Scale, "X=1 Y=2", parsed));
    CHECK(!ParseTransformRow(TransformRow::Scale, "X=a Y=2 Z=3", parsed));
    const Optional<double> mixed[TransformComponentCount] = {1.0, {}, 3.0};
    CHECK(!FormatTransformRow(TransformRow::Scale, mixed, text));
}

TEST(ToolElements_ResetToDefaultButtonShowsOnlyWhenDifferent) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto reset = SharedPtr<ResetToDefaultButton>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && reset);
    REQUIRE(reset.Value()->Initialize());
    int resets = 0;
    reset.Value()->SetOnReset(Delegate<void()>::CreateLambda([&resets]() noexcept { ++resets; }));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(reset.Value()));
    // 기본 모드: 다르지 않으면 숨김(자리 유지), 다르면 보이고 누르면 되돌린다.
    CHECK(reset.Value()->GetVisibility() == Visibility::Hidden);
    reset.Value()->SetDiffers(true);
    REQUIRE(bench.Layout());
    CHECK(reset.Value()->GetVisibility() == Visibility::Visible && reset.Value()->IsEnabled());
    REQUIRE(bench.Click(*reset.Value()));
    CHECK(resets == 1);
    CHECK(!reset.Value()->SupportsKeyboardFocus());
    CHECK(reset.Value()->DefaultAccessibleText().SourcePattern() == "Reset to Default");
    // 자리 맞춤 모드: 다르지 않아도 보이되 비활성(빈 아이콘)이다.
    reset.Value()->SetKeepSlot(true);
    reset.Value()->SetDiffers(false);
    CHECK(reset.Value()->GetVisibility() == Visibility::Visible && !reset.Value()->IsEnabled());
    bench.app.SetRoot({});
}

TEST(ToolElements_TransformScaleLockKeepsProportions) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    // 글자로 치려고 스핀을 끈다(스핀 칸은 누르기 전 편집기가 접혀 있다).
    REQUIRE(row.Value()->Initialize(TransformRow::Scale,
                                    {.fontSize = TransformTestFontSize, .allowSpin = false}));
    CHECK(row.Value()->SetPreserveScaleRatio(true));
    CHECK(row.Value()->IsPreserveScaleRatio());
    REQUIRE(row.Value()->SetComponent(0, 1.0));
    REQUIRE(row.Value()->SetComponent(1, 2.0));
    REQUIRE(row.Value()->SetComponent(2, 4.0));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    // 글자 확정: X를 1 → 2로 바꾸면 비율 2를 다른 축에 곱한다.
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "2");
    CHECK(TransformNear(row.Value()->GetComponent(1).Value(), 4.0));
    CHECK(TransformNear(row.Value()->GetComponent(2).Value(), 8.0));
    // 옛 값이 거의 0이면 다른 축을 고치지 않는다(초점을 먼저 풀어 편집 중 글자가 다시 확정되지
    // 않게 한다 — 초점 칸은 친 글자를 지킨다, UE와 같다).
    (void)bench.app.SetFocus(0, SharedPtr<Element>{});
    REQUIRE(row.Value()->SetComponent(0, 0.0));
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "3");
    CHECK(TransformNear(row.Value()->GetComponent(1).Value(), 4.0));
    // 잠금을 풀면 다른 축은 그대로다.
    REQUIRE(row.Value()->SetPreserveScaleRatio(false));
    bench.TypeAndEnter(*row.Value()->Vector(), 1, "1");
    CHECK(TransformNear(row.Value()->GetComponent(2).Value(), 8.0));
    bench.app.Shutdown();
}

TEST(ToolElements_TransformScaleLockDragUsesStartRatio) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    REQUIRE(row.Value()->Initialize(TransformRow::Scale, {.fontSize = TransformTestFontSize}));
    REQUIRE(row.Value()->SetPreserveScaleRatio(true));
    REQUIRE(row.Value()->SetComponent(0, 1.0));
    REQUIRE(row.Value()->SetComponent(1, 2.0));
    REQUIRE(row.Value()->SetComponent(2, 3.0));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    SpinBox* spin = row.Value()->Vector()->Entry(0)->Spin();
    REQUIRE(spin);
    // 배율 스핀 델타 0.0025: 문턱(5) 뒤 40 px면 +0.1 — 끌기 시작 비율(1:2:3)을 유지한다.
    const Vec2 size = spin->GetGeometry().size;
    const Vec2 at = spin->GetGeometry().render.Apply({size.x * 0.5f, size.y * 0.5f});
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = at, .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{6, 0},
                                    .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{46, 0},
                                    .source = PointerSource::Mouse}));
    const double x = spin->Value();
    REQUIRE(x > 1.0);
    CHECK(TransformNear(row.Value()->GetComponent(1).Value(), 2.0 * x));
    CHECK(TransformNear(row.Value()->GetComponent(2).Value(), 3.0 * x));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Up,
                                    .position = at + Vec2{46, 0},
                                    .source = PointerSource::Mouse}));
    bench.app.Shutdown();
}

TEST(ToolElements_TransformInputResetsCopiesAndPastesRows) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto box = SharedPtr<TransformInputBox>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && box);
    REQUIRE(box.Value()->Initialize({.fontSize = TransformTestFontSize, .multipleTargets = true}));
    TransformInputBox& input = *box.Value();
    int commits = 0;
    input.SetOnComponentCommitted(
        Delegate<void(TransformRow, uint32, double, SpinCommitReason)>::CreateLambda(
            [&commits](TransformRow, uint32, double, SpinCommitReason) noexcept { ++commits; }));
    // 기본값(위치·회전 0, 배율 1)이면 되돌리기가 숨는다.
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        REQUIRE(input.SetComponent(TransformRow::Location, c, 0.0));
        REQUIRE(input.SetComponent(TransformRow::Rotation, c, 0.0));
        REQUIRE(input.SetComponent(TransformRow::Scale, c, 1.0));
    }

    TransformBench bench(allocator);
    REQUIRE(bench.Build(box.Value()));
    CHECK(!input.RowReset(TransformRow::Location)->Differs());
    // 섞인 값도 되돌리기를 보인다(UE).
    REQUIRE(input.SetComponent(TransformRow::Scale, 1, {}));
    CHECK(input.RowReset(TransformRow::Scale)->Differs());
    // 다른 값 → 누르면 기본값으로 돌아가고 성분마다 확정 콜백이 온다.
    REQUIRE(input.SetComponent(TransformRow::Location, 0, 50.0));
    REQUIRE(bench.Layout());
    ResetToDefaultButton* reset = input.RowReset(TransformRow::Location);
    REQUIRE(reset && reset->Differs());
    REQUIRE(bench.Click(*reset));
    CHECK(input.GetComponent(TransformRow::Location, 0).Value() == 0.0);
    CHECK(commits == TransformComponentCount && !reset->Differs());

    // Copy·Paste(UE 형식 글자) — 회전 Euler는 그대로 지킨다(yaw 190).
    REQUIRE(input.SetComponent(TransformRow::Rotation, 2, 190.0));
    REQUIRE(input.CopyRow(TransformRow::Rotation));
    CHECK(StringView(g_clipboard, g_clipboardSize) == "P=0.000000 Y=190.000000 R=0.000000");
    REQUIRE(input.SetComponent(TransformRow::Rotation, 2, 0.0));
    REQUIRE(input.PasteRow(TransformRow::Rotation));
    CHECK(input.GetComponent(TransformRow::Rotation, 2).Value() == 190.0);
    CHECK(input.CopyRow(TransformRow::Scale).Error() == ErrorCode::InvalidArgument);

    // Transform 편의는 quaternion을 거쳐 정규화된다(yaw 190 → −170).
    const Transform turned(Rotator<double>(0.0, 190.0, 0.0).ToQuaternion(), Vec3d(1.0, 2.0, 3.0),
                           Vec3d::One());
    REQUIRE(input.SetTransform(turned));
    CHECK(TransformNear(input.GetComponent(TransformRow::Rotation, 2).Value(), -170.0));
    CHECK(input.GetComponent(TransformRow::Location, 1).Value() == 2.0);
    bench.app.Shutdown();
}

// 회전 행은 RotatorInputBox 콜백으로 잇는다 — Rotator()로 꺼낸 상자의 Rotator 콜백도 산다(34.3절).
TEST(ToolElements_TransformRotationRowKeepsRotatorCallbacks) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    REQUIRE(row.Value()->Initialize(TransformRow::Rotation,
                                    {.fontSize = TransformTestFontSize, .allowSpin = false}));
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        REQUIRE(row.Value()->SetComponent(c, 0.0));
    }

    int rotatorCommits = 0;
    int rowCommits = 0;
    row.Value()->Rotator()->SetOnRotatorCommitted(
        Delegate<void(const Rotator<double>&, SpinCommitReason)>::CreateLambda(
            [&rotatorCommits](const Rotator<double>& value, SpinCommitReason) noexcept {
                rotatorCommits += value.roll == 15.0 ? 1 : 0;
            }));
    row.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [&rowCommits](uint32 component, double value, SpinCommitReason) noexcept {
                rowCommits += component == 0 && value == 15.0 ? 1 : 0;
            }));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "15");
    CHECK(rotatorCommits == 1 && rowCommits == 1);
    bench.app.Shutdown();
}

// 배율 잠금은 비율로 바뀐 다른 축도 알린다(바꾼 성분 먼저 — 34.3절). 끌기는 0을 지나도 시작 비율을
// 지킨다.
TEST(ToolElements_TransformScaleLockReportsEveryAxis) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto typed = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && typed);
    REQUIRE(typed.Value()->Initialize(TransformRow::Scale,
                                      {.fontSize = TransformTestFontSize, .allowSpin = false}));
    REQUIRE(typed.Value()->SetPreserveScaleRatio(true));
    REQUIRE(typed.Value()->SetComponent(0, 1.0));
    REQUIRE(typed.Value()->SetComponent(1, 2.0));
    REQUIRE(typed.Value()->SetComponent(2, 4.0));
    uint32 order[TransformComponentCount * 2] = {};
    double values[TransformComponentCount * 2] = {};
    usize reports = 0;
    typed.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [&](uint32 component, double value, SpinCommitReason) noexcept {
                if (reports < TransformComponentCount * 2) {
                    order[reports] = component;
                    values[reports] = value;
                }

                ++reports;
            }));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(typed.Value()));
    bench.TypeAndEnter(*typed.Value()->Vector(), 0, "2");
    REQUIRE(reports == TransformComponentCount);
    CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2);
    CHECK(TransformNear(values[0], 2.0) && TransformNear(values[1], 4.0) &&
          TransformNear(values[2], 8.0));
    // 잠금을 풀면 바꾼 성분만 알린다(초점을 먼저 풀어 X 칸의 초점 잃음 확정을 앞에 끝낸다).
    REQUIRE(typed.Value()->SetPreserveScaleRatio(false));
    (void)bench.app.SetFocus(0, SharedPtr<Element>{});
    const usize unlocked = reports;
    bench.TypeAndEnter(*typed.Value()->Vector(), 1, "5");
    CHECK(reports == unlocked + 1);
    bench.app.Shutdown();

    auto dragged =
        SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(dragged);
    REQUIRE(dragged.Value()->Initialize(TransformRow::Scale, {.fontSize = TransformTestFontSize}));
    REQUIRE(dragged.Value()->SetPreserveScaleRatio(true));
    REQUIRE(dragged.Value()->SetComponent(0, 1.0));
    REQUIRE(dragged.Value()->SetComponent(1, 2.0));
    REQUIRE(dragged.Value()->SetComponent(2, 3.0));
    int otherChanges = 0;
    dragged.Value()->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [&otherChanges](uint32 component, double) noexcept {
            otherChanges += component != 0 ? 1 : 0;
        }));
    TransformBench dragBench(allocator);
    REQUIRE(dragBench.Build(dragged.Value()));
    SpinBox* spin = dragged.Value()->Vector()->Entry(0)->Spin();
    REQUIRE(spin);
    // 배율 스핀 델타 0.0025: 문턱(5) 뒤 −600 px면 −1.5 — X가 1 → −0.5로 0을 지난다.
    const Vec2 size = spin->GetGeometry().size;
    const Vec2 at = spin->GetGeometry().render.Apply({size.x * 0.5f, size.y * 0.5f});
    REQUIRE(dragBench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = at, .source = PointerSource::Mouse}));
    REQUIRE(dragBench.app.RoutePointer({.type = PointerEventType::Move,
                                        .position = at - Vec2{6, 0},
                                        .source = PointerSource::Mouse}));
    REQUIRE(dragBench.app.RoutePointer({.type = PointerEventType::Move,
                                        .position = at - Vec2{606, 0},
                                        .source = PointerSource::Mouse}));
    const double x = spin->Value();
    REQUIRE(x < 0.0);
    CHECK(TransformNear(dragged.Value()->GetComponent(1).Value(), 2.0 * x));
    CHECK(TransformNear(dragged.Value()->GetComponent(2).Value(), 3.0 * x));
    CHECK(otherChanges >= 2);
    REQUIRE(dragBench.app.RoutePointer({.type = PointerEventType::Up,
                                        .position = at - Vec2{606, 0},
                                        .source = PointerSource::Mouse}));
    dragBench.app.Shutdown();
}

// constrainScale을 끄면 잠금이어도 다른 축을 고치지 않고 바꾼 성분만 알린다(34.3절 개정 5 — 비율은
// 호출자가 맞춘다). 잠금 버튼은 그대로 만든다.
TEST(ToolElements_TransformScaleLockWithoutConstrain) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    REQUIRE(row.Value()->Initialize(TransformRow::Scale, {.fontSize = TransformTestFontSize,
                                                          .allowSpin = false,
                                                          .embedScaleLock = false,
                                                          .constrainScale = false}));
    REQUIRE(row.Value()->ScaleLock());
    REQUIRE(row.Value()->SetPreserveScaleRatio(true));
    CHECK(row.Value()->IsPreserveScaleRatio());
    REQUIRE(row.Value()->SetComponent(0, 1.0));
    REQUIRE(row.Value()->SetComponent(1, 2.0));
    REQUIRE(row.Value()->SetComponent(2, 4.0));
    usize reports = 0;
    row.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [&reports](uint32, double, SpinCommitReason) noexcept { ++reports; }));
    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "2");
    CHECK(reports == 1u);
    CHECK(TransformNear(row.Value()->GetComponent(0).Value(), 2.0));
    CHECK(TransformNear(row.Value()->GetComponent(1).Value(), 2.0));
    CHECK(TransformNear(row.Value()->GetComponent(2).Value(), 4.0));
    bench.app.Shutdown();
}

// 위치 단위 표시를 켜면 "1m"을 cm로 받는다(34.3절).
TEST(ToolElements_TransformLocationAcceptsUnitText) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    REQUIRE(row.Value()->Initialize(
        TransformRow::Location,
        {.fontSize = TransformTestFontSize, .allowSpin = false, .displayLocationUnits = true}));
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        REQUIRE(row.Value()->SetComponent(c, 0.0));
    }

    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "1m");
    CHECK(TransformNear(row.Value()->GetComponent(0).Value(), 100.0));
    bench.app.Shutdown();
}

// 위치 단위 표시를 꺼도(기본) 기호만 숨기고 "1m"을 cm로 받는다. 단위 없는 칸의 수식도 그대로
// 받는다(24.4절 단위 숨김 — 15장 G1, UE는 단위 입력을 받지 않는다).
TEST(ToolElements_TransformLocationHidesUnitButAcceptsUnitText) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto row = SharedPtr<TransformRowValue>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && row);
    REQUIRE(row.Value()->Initialize(TransformRow::Location,
                                    {.fontSize = TransformTestFontSize, .allowSpin = false}));
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        REQUIRE(row.Value()->SetComponent(c, 0.0));
    }

    TransformBench bench(allocator);
    REQUIRE(bench.Build(row.Value()));
    bench.TypeAndEnter(*row.Value()->Vector(), 0, "1m");
    CHECK(TransformNear(row.Value()->GetComponent(0).Value(), 100.0));
    CHECK(row.Value()->Vector()->Entry(0)->TextBox()->Editor().GetText() == "100.0");
    bench.TypeAndEnter(*row.Value()->Vector(), 1, "2^3");
    CHECK(TransformNear(row.Value()->GetComponent(1).Value(), 8.0));
    bench.app.Shutdown();
}

// 실행 중 스핀 끄기(대상 여럿 — 34.3절)와 Paste가 칸이 자른 값을 알림.
TEST(ToolElements_TransformInputSwitchesSpinAndReportsClampedPaste) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto box = SharedPtr<TransformInputBox>::TryMake(allocator, allocator, shaper, TestPlatform);
    REQUIRE(shaper && box);
    REQUIRE(box.Value()->Initialize({.fontSize = TransformTestFontSize, .multipleTargets = true}));
    TransformInputBox& input = *box.Value();
    NumericEntryBox* entry = input.RowValue(TransformRow::Location)->Vector()->Entry(0);
    REQUIRE(entry);
    CHECK(input.IsMultipleTargets() && !entry->IsSpinAllowed());
    REQUIRE(input.SetMultipleTargets(false));
    CHECK(!input.IsMultipleTargets() && entry->IsSpinAllowed());

    REQUIRE(input.RowValue(TransformRow::Rotation)->Rotator()->SetSliderRange(-90.0, 90.0));
    for (uint32 c = 0; c < TransformComponentCount; ++c) {
        REQUIRE(input.SetComponent(TransformRow::Rotation, c, 0.0));
    }

    double pitch = 0.0;
    input.SetOnComponentCommitted(
        Delegate<void(TransformRow, uint32, double, SpinCommitReason)>::CreateLambda(
            [&pitch](TransformRow row, uint32 component, double value, SpinCommitReason) noexcept {
                if (row == TransformRow::Rotation && component == RotatorPitchComponent) {
                    pitch = value;
                }
            }));
    REQUIRE(WriteTestClipboard("P=200.000000 Y=0.000000 R=0.000000"));
    REQUIRE(input.PasteRow(TransformRow::Rotation));
    CHECK(input.GetComponent(TransformRow::Rotation, RotatorPitchComponent).Value() == 90.0);
    CHECK(pitch == 90.0);
    // 형식이 틀린 글자는 아무것도 바꾸지 않는다.
    REQUIRE(WriteTestClipboard("P=1 R=2"));
    CHECK(!input.PasteRow(TransformRow::Rotation));
    CHECK(input.GetComponent(TransformRow::Rotation, RotatorPitchComponent).Value() == 90.0);
}

} // namespace rocks::ui
