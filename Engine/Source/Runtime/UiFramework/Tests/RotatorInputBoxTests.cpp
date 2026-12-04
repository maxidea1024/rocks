#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/AxisColors.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>

#include "RichTextTestSupport.h"

// 회전 입력 시험이다(Docs/Design/UiToolkit 34.2절 — UE SNumericRotatorInputBox): 성분
// 대응(Roll·Pitch· Yaw ↔ Rotator 필드), swizzle 검사, 도 단위 표시, 섞인 값 콜백 규칙, 슬라이더
// 범위가 값 범위도 정함, 기본 스핀 끌기와 끌기 시작·끝 콜백.

namespace rocks::ui {

namespace {

constexpr float RotatorFontSize = 12.0f;
constexpr Vec2 RotatorView{360, 24};

struct RotatorBench {
    explicit RotatorBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(Allocator& allocator, const RotatorInputOptions& options = {}) noexcept {
        auto made = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        shaper = made.Value();
        auto box = SharedPtr<RotatorInputBox>::TryMake(allocator, allocator, shaper, Platform{});
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        rotator = box.Value();
        auto ready = rotator->Initialize(RotatorFontSize, options);
        if (!ready) {
            return ready;
        }

        app.SetRoot(rotator);
        return Layout();
    }

    Result<void> Layout() noexcept {
        return app.PrepareLayout(Geometry::Root(RotatorView, {}), 1);
    }

    StringView BoxText(uint32 component) const noexcept {
        return rotator->Vector()->Entry(component)->TextBox()->Editor().GetText();
    }

    void TypeAndEnter(uint32 component, StringView text) noexcept {
        EditableText& editor = rotator->Vector()->Entry(component)->TextBox()->Editor();
        (void)app.SetFocus(0, SharedPtr<Element>{});
        (void)app.SetFocus(0, editor, FocusCause::Pointer);
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    Application app;
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<RotatorInputBox> rotator;
};

} // namespace

TEST(UiFramework_RotatorInputBoxRejectsInvalidSwizzle) {
    SystemAllocator allocator;
    const RotatorInputOptions repeated{.swizzle = {0, 0, 1}};
    const RotatorInputOptions outside{.swizzle = {0, 1, 3}};
    const RotatorInputOptions* cases[] = {&repeated, &outside};
    for (const RotatorInputOptions* options : cases) {
        auto box = SharedPtr<RotatorInputBox>::TryMake(allocator, allocator,
                                                       SharedPtr<TextShaper>{}, Platform{});
        REQUIRE(box);
        auto made = box.Value()->Initialize(RotatorFontSize, *options);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(UiFramework_RotatorInputBoxMapsComponentsAndShowsDegrees) {
    SystemAllocator allocator;
    RotatorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.colorAxisLabels = true}));
    // Rotator(pitch, yaw, roll) — 성분 0 Roll, 1 Pitch, 2 Yaw(UE 축 순서).
    REQUIRE(bench.rotator->SetRotator(Rotator<double>(10.0, 20.0, 30.0)));
    REQUIRE(bench.Layout());
    CHECK(bench.rotator->GetComponent(RotatorRollComponent).Value() == 30.0);
    CHECK(bench.rotator->GetComponent(RotatorPitchComponent).Value() == 10.0);
    CHECK(bench.rotator->GetComponent(RotatorYawComponent).Value() == 20.0);
    const Optional<Rotator<double>> back = bench.rotator->GetRotator();
    REQUIRE(back);
    CHECK(back->pitch == 10.0 && back->yaw == 20.0 && back->roll == 30.0);
    // 축 색은 X 빨강·Y 초록·Z 파랑이다.
    CHECK(bench.rotator->Vector()->ComponentColor(RotatorRollComponent) == AxisColorX);
    CHECK(bench.rotator->Vector()->ComponentColor(RotatorYawComponent) == AxisColorZ);
    // 도(°) 단위가 보이고, 끄면 숫자만 남는다.
    CHECK(bench.BoxText(RotatorRollComponent).Contains("\xC2\xB0"));
    REQUIRE(bench.rotator->SetDisplayUnits(false));
    REQUIRE(bench.Layout());
    CHECK(!bench.BoxText(RotatorRollComponent).Contains("\xC2\xB0"));
    CHECK(!bench.rotator->SetComponent(RotatorComponentCount, 1.0));
    bench.app.Shutdown();
}

TEST(UiFramework_RotatorInputBoxReportsRotatorOnlyWhenDetermined) {
    SystemAllocator allocator;
    RotatorBench bench(allocator);
    // 글자로 치려면 스핀을 끈다(스핀 칸은 누르기 전 편집기가 접혀 있다 — 끌기는 따로 본다).
    REQUIRE(bench.Build(allocator, {.allowSpin = false, .displayUnits = false}));
    int components = 0;
    int rotators = 0;
    Rotator<double> committed;
    bench.rotator->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [&components](uint32, double, SpinCommitReason) noexcept { ++components; }));
    bench.rotator->SetOnRotatorCommitted(
        Delegate<void(const Rotator<double>&, SpinCommitReason)>::CreateLambda(
            [&](const Rotator<double>& value, SpinCommitReason) noexcept {
                ++rotators;
                committed = value;
            }));
    REQUIRE(bench.rotator->SetRotator(Rotator<double>(1.0, 2.0, 3.0)));
    // Yaw가 섞이면 회전 콜백을 부르지 않는다(섞인 값을 0으로 채우지 않는다).
    REQUIRE(bench.rotator->SetComponent(RotatorYawComponent, {}));
    CHECK(!bench.rotator->GetRotator());
    bench.TypeAndEnter(RotatorRollComponent, "45");
    CHECK(components == 1 && rotators == 0);
    REQUIRE(bench.rotator->SetComponent(RotatorYawComponent, 90.0));
    // 다음 칸으로 초점이 옮겨 가면 Roll 칸도 초점을 잃으며 다시 확정한다(UE OnUserMovedFocus) —
    // 이때는 세 성분이 정해져 회전 콜백도 온다. 그 뒤 Pitch 확정이 또 회전 콜백을 부른다.
    bench.TypeAndEnter(RotatorPitchComponent, "15");
    CHECK(components == 3 && rotators == 2);
    CHECK(committed.roll == 45.0 && committed.pitch == 15.0 && committed.yaw == 90.0);
    bench.app.Shutdown();
}

TEST(UiFramework_RotatorInputBoxSliderRangeAlsoClampsValues) {
    SystemAllocator allocator;
    RotatorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.allowSpin = false, .displayUnits = false}));
    REQUIRE(bench.rotator->SetRotator({}));
    // UE처럼 슬라이더 범위가 값 범위도 정한다 — 글자 입력도 잘린다.
    REQUIRE(bench.rotator->SetSliderRange(-90.0, 90.0));
    bench.TypeAndEnter(RotatorYawComponent, "200");
    CHECK(bench.rotator->GetComponent(RotatorYawComponent).Value() == 90.0);
    // 값 범위만 따로 넓히면 그것이 이긴다.
    REQUIRE(bench.rotator->SetValueRange(-360.0, 360.0));
    bench.TypeAndEnter(RotatorYawComponent, "200");
    CHECK(bench.rotator->GetComponent(RotatorYawComponent).Value() == 200.0);
    bench.app.Shutdown();
}

TEST(UiFramework_RotatorInputBoxSpinsByDefault) {
    SystemAllocator allocator;
    RotatorBench bench(allocator);
    REQUIRE(bench.Build(allocator, {.displayUnits = false}));
    REQUIRE(bench.rotator->SetRotator({}));
    REQUIRE(bench.Layout());
    uint32 began = RotatorComponentCount;
    double ended = -1;
    bench.rotator->SetOnBeginSliderMovement(Delegate<void(uint32)>::CreateLambda(
        [&began](uint32 component) noexcept { began = component; }));
    bench.rotator->SetOnEndSliderMovement(Delegate<void(uint32, double)>::CreateLambda(
        [&ended](uint32, double value) noexcept { ended = value; }));
    SpinBox* spin = bench.rotator->Vector()->Entry(RotatorRollComponent)->Spin();
    REQUIRE(spin);
    // 스핀 델타 1·선형 감도 1: 문턱 뒤 12 px이면 +12.
    const Vec2 size = spin->GetGeometry().size;
    const Vec2 at = spin->GetGeometry().render.Apply({size.x * 0.5f, size.y * 0.5f});
    REQUIRE(bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = at, .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{6, 0},
                                    .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Move,
                                    .position = at + Vec2{18, 0},
                                    .source = PointerSource::Mouse}));
    REQUIRE(bench.app.RoutePointer({.type = PointerEventType::Up,
                                    .position = at + Vec2{18, 0},
                                    .source = PointerSource::Mouse}));
    CHECK(began == RotatorRollComponent);
    CHECK(ended == 12.0);
    CHECK(bench.rotator->GetComponent(RotatorRollComponent).Value() == 12.0);
    bench.app.Shutdown();
}

TEST(UiFramework_RotatorInputBoxToolTipNamesTheAxis) {
    SystemAllocator allocator;
    RotatorBench bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.rotator->SetRotator(Rotator<double>(10.0, 20.0, 30.0)));
    REQUIRE(bench.Layout());
    // 이름은 툴팁 앞말로만 쓴다("Roll: 값" — UE 171–178·204행).
    const StringView names[RotatorComponentCount] = {"Roll: ", "Pitch: ", "Yaw: "};
    for (uint32 c = 0; c < RotatorComponentCount; ++c) {
        auto tip = bench.rotator->Vector()->Entry(c)->MakeToolTip();
        REQUIRE(tip);
        CHECK(bench.shaper->last.View().StartsWith(names[c]));
    }

    bench.app.Shutdown();
}

} // namespace rocks::ui
