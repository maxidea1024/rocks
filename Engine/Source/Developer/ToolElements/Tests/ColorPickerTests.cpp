#include "ToolElementsTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <ToolElements/Colors/ColorSquare.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Colors/ColorArea.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorSlider.h>
#include <ToolElements/Colors/ColorThemeBar.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <ToolElements/Colors/ColorWheel.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 고급 선택기 시험이다(Docs/Design/UiToolkit 25.6절 — UE SColorPicker): 처음 상태, 갱신 조건 조합
// (실시간·놓을 때만·확인 때만·인라인), 휠 V·A 보정, 확인·취소·닫기 규칙과 콜백 순서, 16진(같은
// 글자· 잘못된 글자·sRGB), 성능 느림(콜백 안 시계 전진), 모드 전환(오른쪽 누름 저장 안 함·버튼
// 저장), Esc, 테마(막대·견본 "+"·테마 고르기 알파·확인과 인라인의 최근 색·테마 막대 숨기기).

namespace rocks::ui {

namespace {

constexpr float PickerFontSize = 10.0f;

struct PickerBench {
    explicit PickerBench(Allocator& allocator) noexcept : app(allocator) {
        app.SetClock(clock.Function());
    }

    Result<void> Build(Allocator& allocator, ColorPickerArgs&& args) noexcept {
        auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        auto made =
            SharedPtr<ColorPicker>::TryMake(allocator, allocator, shaper.Value(), Platform{});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        picker = made.Value();
        args.onCommitted =
            Delegate<void(LinearColor)>::CreateLambda([this](LinearColor color) noexcept {
                ++commits;
                lastCommitted = color;
                clock.Advance(commitCost);
            });
        args.onInteractiveBegin = Delegate<void()>::CreateLambda([this]() noexcept { ++begins; });
        args.onInteractiveEnd = Delegate<void()>::CreateLambda([this]() noexcept { ++ends; });
        args.onClosed = Delegate<void()>::CreateLambda([this]() noexcept { ++closes; });
        args.onSettingsChanged = Delegate<void(const ColorPickerSettings&)>::CreateLambda(
            [this](const ColorPickerSettings&) noexcept { ++settingsChanges; });
        auto ready = picker->Initialize(Move(args), PickerFontSize);
        if (!ready) {
            return ready;
        }

        picker->SetOnRequestClose(
            Delegate<void()>::CreateLambda([this]() noexcept { ++closeRequests; }));
        app.SetRoot(picker);
        return Relayout();
    }

    Result<void> Relayout() noexcept {
        return app.PrepareLayout(Geometry::Root(picker->ComputeDesiredSize(1), {}), 1);
    }

    void Click(const Element& target) noexcept {
        const Geometry& geometry = target.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        (void)Pointer(PointerEventType::Down, at);
        (void)Pointer(PointerEventType::Up, at);
    }

    Result<bool> Pointer(PointerEventType type, Vec2 at,
                         input::MouseButton button = input::MouseButton::Left) noexcept {
        return app.RoutePointer({.type = type, .position = at, .button = button});
    }

    // 색상환 안 로컬 점(색 영역 원점 기준)을 창 좌표로.
    Vec2 WheelPoint(Vec2 local) const noexcept {
        return picker->ActiveArea()->GetGeometry().render.Apply(local);
    }

    ManualClock clock;
    Application app;
    SharedPtr<ColorPicker> picker;
    double commitCost = 0;
    int commits = 0;
    int begins = 0;
    int ends = 0;
    int closes = 0;
    int closeRequests = 0;
    int settingsChanges = 0;
    LinearColor lastCommitted{};
};

bool PickerNear(float a, float b, float tolerance = 1e-3f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

} // namespace

TEST(ToolElements_ColorPickerShowsTheInitialColor) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {1, 0, 0, 0.5f};
    REQUIRE(bench.Build(allocator, Move(args)));
    // 내용 폭 462(UE DEFAULT_WINDOW_SIZE)에 팝업 틀(창 틀 여백)을 더한다. 위에는 제목 막대가 있다.
    const WindowStyle& window = DefaultWindowStyle();
    CHECK(bench.picker->ComputeDesiredSize(1).x ==
          462 + window.borderPadding.x + window.borderPadding.z);
    CHECK(bench.picker->ActiveArea()->GetGeometry().render.Apply({}).y ==
          window.borderPadding.y + window.buttonSize.y + DefaultColorPickerStyle().padding);
    CHECK(bench.picker->CurrentColor() == LinearColor(1, 0, 0, 0.5f));
    CHECK(PickerNear(bench.picker->CurrentHsv().g, 1) &&
          PickerNear(bench.picker->CurrentHsv().b, 1));
    REQUIRE(bench.picker->Slider(ColorPickerChannel::Red));
    CHECK(bench.picker->Slider(ColorPickerChannel::Red)->Value() == 1.0);
    CHECK(bench.picker->Slider(ColorPickerChannel::Alpha)->Value() == 0.5);
    // 16진은 sRGB 대문자 8자리다.
    char hex[Color::HexTextCapacity] = {};
    bench.picker->WriteHexText(hex);
    CHECK(StringView(hex) == "FF000080");
    REQUIRE(bench.picker->HexBox());
    CHECK(bench.picker->HexBox()->Editor().GetText() == "FF000080");
    CHECK(bench.commits == 0);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerRefreshPoliciesFollowUe) {
    SystemAllocator allocator;
    // 기본: 끄는 동안 실시간 반영, 끝에도 반영.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {1, 1, 1, 1};
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.begins == 1 && bench.commits == 1);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.ends == 1 && bench.commits == 2);
        bench.app.Shutdown();
    }

    // 놓을 때만: 끄는 동안 반영하지 않고 끝에 한 번.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnMouseUp = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.commits == 0);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.commits == 1);
        bench.app.Shutdown();
    }

    // 확인 때만: 끝에도 반영하지 않고 확인에서 반영한다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnOk = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(bench.commits == 0);
        bench.picker->Ok();
        CHECK(bench.commits == 1 && bench.closeRequests == 1);
        bench.app.Shutdown();
    }

    // 인라인 + 확인 때만: 인라인은 확인이 없어 실시간으로 반영한다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.onlyRefreshOnOk = true;
        args.inlineForm = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        CHECK(!bench.picker->HexBox());
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(bench.commits == 1);
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        bench.app.Shutdown();
    }
}

TEST(ToolElements_ColorPickerWheelRestoresValueAndAlpha) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {0, 0, 0, 0};
    REQUIRE(bench.Build(allocator, Move(args)));
    // 검정·투명에서 휠을 누르면 V = 1·A = 1이다(UE 1050–1062행).
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
    CHECK(PickerNear(bench.picker->CurrentHsv().b, 1) &&
          PickerNear(bench.picker->CurrentHsv().a, 1));
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerOkCancelAndCloseRules) {
    SystemAllocator allocator;
    // 취소: 취소 콜백이 없으면 처음 색으로 강제 반영 + 닫기 요청.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({190, 100})));
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({190, 100}));
        bench.picker->Cancel();
        CHECK(bench.closeRequests == 1);
        CHECK(PickerNear(bench.lastCommitted.r, 0.2f) && PickerNear(bench.lastCommitted.b, 0.6f));
        bench.picker->NotifyClosed();
        bench.picker->NotifyClosed();
        CHECK(bench.closes == 1);
        bench.app.Shutdown();
    }

    // 취소 콜백이 있으면 그것만 처음 색으로 부른다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        LinearColor cancelled{};
        args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
            [&cancelled](LinearColor color) noexcept { cancelled = color; });
        REQUIRE(bench.Build(allocator, Move(args)));
        const int commits = bench.commits;
        bench.picker->Cancel();
        CHECK(PickerNear(cancelled.g, 0.4f) && bench.commits == commits);
        bench.app.Shutdown();
    }

    // 확인·취소 없이 닫힘: 확인 때만 갱신이면 처음 색으로 되돌리고, 끄는 중이면 끝을 먼저 낸다.
    {
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.initialColor = {0.2f, 0.4f, 0.6f, 1};
        args.onlyRefreshOnOk = true;
        REQUIRE(bench.Build(allocator, Move(args)));
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({190, 100})));
        CHECK(bench.picker->IsInteractive());
        bench.picker->NotifyClosed();
        CHECK(!bench.picker->IsInteractive() && bench.ends == 1 && bench.closes == 1);
        // 확인 때만이고 인라인이 아니면 되돌림 반영도 막힌다(UE와 같다).
        CHECK(bench.commits == 0);
        bench.app.Shutdown();
    }
}

TEST(ToolElements_ColorPickerHexCommitsParsesAndRejects) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {3, 0, 0, 1};
    REQUIRE(bench.Build(allocator, Move(args)));
    EditableTextBox& box = *bench.picker->HexBox();
    EditableText& editor = box.Editor();
    const auto type = [&](StringView text) noexcept {
        (void)bench.app.SetFocus(0, editor, FocusCause::Pointer);
        editor.SelectAllText();
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)bench.app.RouteKey(0,
                                     input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }

        (void)bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    };
    // 표시값(HDR을 1로 자른 FF0000FF)과 같은 글자는 아무것도 하지 않는다 — HDR이 잘리지 않는다.
    type("FF0000FF");
    CHECK(bench.picker->CurrentColor().r == 3.0f && bench.commits == 0);
    // 잘못된 글자는 오류 표시이고 색은 그대로다.
    type("XYZ");
    CHECK(box.HasError() && bench.picker->CurrentColor().r == 3.0f);
    // sRGB 16진(80 → 선형 약 0.216), 오류는 지운다.
    type("#008000");
    CHECK(!box.HasError());
    CHECK(PickerNear(bench.picker->CurrentColor().g, LinearColor::FromSRGB(Color(0, 0x80, 0)).g) &&
          bench.picker->CurrentColor().r == 0.0f);
    CHECK(bench.commits == 1);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerPausesLiveUpdatesWhenCommitsAreSlow) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    REQUIRE(bench.Build(allocator, Move(args)));
    // 반영 콜백이 0.2초 걸린다(콜백 안에서 수동 시계를 앞당긴다).
    bench.commitCost = 0.2;
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
    CHECK(bench.commits == 1 && bench.picker->IsPerformanceLimited());
    // 느린 동안 끄는 이동은 반영하지 않는다.
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.WheelPoint({150, 140})));
    CHECK(bench.commits == 1);
    // 끝은 반영하고(빠르면) 표지를 푼다.
    bench.commitCost = 0;
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
    CHECK(bench.commits == 2 && !bench.picker->IsPerformanceLimited());
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerCyclesModesAndHandlesEscape) {
    SystemAllocator allocator;
    PickerBench bench(allocator);
    ColorPickerArgs args;
    REQUIRE(bench.Build(allocator, Move(args)));
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Wheel);
    // 색 영역 오른쪽 누름은 다음 모드이고 저장하지 않는다.
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({20, 20}),
                          input::MouseButton::Right));
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Spectrum && bench.settingsChanges == 0);
    (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({20, 20}),
                        input::MouseButton::Right);
    // 모드 바꾸기(버튼과 같은 경로)는 저장한다.
    bench.picker->SetMode(ColorPickerMode::Square, true);
    CHECK(bench.picker->Settings().mode == ColorPickerMode::Square && bench.settingsChanges == 1);
    // Esc는 취소다.
    REQUIRE(bench.app.SetFocus(0, *bench.picker->ActiveArea(), FocusCause::Pointer));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(bench.closeRequests == 1);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerAddsThemeColorsAndRecents) {
    SystemAllocator allocator;
    ColorThemeStore themes(allocator);
    PickerBench bench(allocator);
    ColorPickerArgs args;
    args.initialColor = {1, 0, 0, 1};
    args.useAlpha = false;
    args.themes = &themes;
    REQUIRE(bench.Build(allocator, Move(args)));
    REQUIRE(bench.picker->ThemeBar() && bench.picker->ThemesButton());
    // 최근 색이면 견본 "+"가 없고, 테마를 고르면 생긴다.
    CHECK(bench.picker->PreviewAddButton(false)->GetVisibility() == Visibility::Collapsed);
    REQUIRE(themes.SelectTheme(0));
    REQUIRE(bench.Relayout());
    REQUIRE(bench.picker->PreviewAddButton(false)->GetVisibility() == Visibility::Visible);
    // 이전 색 견본 "+"는 처음 색(빨강 — H 0)을 테마 맨 앞에 더한다.
    bench.Click(*bench.picker->PreviewAddButton(true));
    REQUIRE(themes.Theme(0).colors.Size() == 1);
    CHECK(PickerNear(themes.Theme(0).colors[0].hsv.r, 0) &&
          PickerNear(themes.Theme(0).colors[0].hsv.g, 1));
    // 테마 견본을 고르면 알파를 안 쓰므로 A = 1로 강제 갱신한다(UE 1007–1017행).
    REQUIRE(themes.AddColor({120, 1, 1, 0.25f}));
    REQUIRE(bench.Relayout());
    ColorThemeBar& bar = *bench.picker->ThemeBar();
    const Box2<float> swatch = bar.SwatchBounds(0);
    const Vec2 center = bar.GetGeometry().render.Apply((swatch.min + swatch.max) * 0.5f);
    const int commits = bench.commits;
    (void)bench.Pointer(PointerEventType::Down, center);
    (void)bench.Pointer(PointerEventType::Up, center);
    CHECK(PickerNear(bench.picker->CurrentHsv().r, 120) && bench.picker->CurrentHsv().a == 1.0f);
    CHECK(bench.commits == commits + 1);
    // 확인은 처음과 다르면 최근 색에 더한다.
    bench.picker->Ok();
    REQUIRE(themes.Recents().Size() == 1);
    CHECK(PickerNear(themes.Recents()[0].r, 120));
    bench.app.Shutdown();
}

TEST(ToolElements_ColorPickerTogglesThemesAndRecordsInlineRecents) {
    SystemAllocator allocator;
    // 테마 표시 버튼은 막대를 숨기고(높이가 줄고) 설정 바뀜을 알린다.
    {
        ColorThemeStore themes(allocator);
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.themes = &themes;
        REQUIRE(bench.Build(allocator, Move(args)));
        const float shown = bench.picker->ComputeDesiredSize(1).y;
        bench.Click(*bench.picker->ThemesButton());
        CHECK(!bench.picker->Settings().showThemes && bench.settingsChanges == 1);
        // 막대 한 줄(24) + 바탕 여백 8·8 + 행 간격 16이 빠진다.
        CHECK(bench.picker->ComputeDesiredSize(1).y ==
              shown - (ThemeBarCellSize + DefaultColorPickerStyle().themePadding * 2 +
                       DefaultColorPickerStyle().rowGap));
        bench.app.Shutdown();
    }

    // 인라인은 상호작용 끝에 바뀐 색만 최근 색에 더한다(막대는 없다).
    {
        ColorThemeStore themes(allocator);
        PickerBench bench(allocator);
        ColorPickerArgs args;
        args.inlineForm = true;
        args.themes = &themes;
        REQUIRE(bench.Build(allocator, Move(args)));
        CHECK(!bench.picker->ThemeBar());
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        CHECK(themes.Recents().IsEmpty());
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        REQUIRE(themes.Recents().Size() == 1);
        const uint64 revision = themes.Revision();
        REQUIRE(bench.Pointer(PointerEventType::Down, bench.WheelPoint({150, 100})));
        (void)bench.Pointer(PointerEventType::Up, bench.WheelPoint({150, 100}));
        CHECK(themes.Revision() == revision);
        bench.app.Shutdown();
    }
}

// 선택기 배치 여백은 활성 "ColorPicker" 항목을 따른다(Docs/Design/UiToolkit 42.7절 UWS4a): 바탕
// 여백·행 간격·열 간격을 늘리면 원하는 크기와 색 영역 자리가 따르고, 막대 레이블 간격과 사각형 막대
// 간격도 같은 항목을 읽는다.
TEST(ToolElements_ColorPickerLayoutFollowsTheme) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ColorPickerStyle>(ColorPickerStyleName));
    PickerBench bench(allocator);
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.Build(allocator, ColorPickerArgs{}));
    const Vec2 before = bench.picker->ComputeDesiredSize(1);
    const WindowStyle& window = DefaultWindowStyle();
    const float top = window.borderPadding.y + window.buttonSize.y;
    REQUIRE(bench.picker->ActiveArea() && bench.picker->Slider(ColorPickerChannel::Red));
    CHECK(bench.picker->ActiveArea()->GetGeometry().render.Apply({}).y ==
          top + DefaultColorPickerStyle().padding);

    ColorPickerStyle wide = *core->Find<ColorPickerStyle>(ColorPickerStyleName);
    wide.padding += 4;
    wide.rowGap += 6;
    wide.columnGap += 10;
    wide.sliderLabelGap = 12;
    wide.sliderGap += 2;
    REQUIRE(core->Set<ColorPickerStyle>(ColorPickerStyleName, wide));
    REQUIRE(bench.Relayout());
    REQUIRE(bench.Relayout());
    // 폭: 바탕 여백 둘 + 열 간격, 높이: 바탕 여백 둘 + 행 간격 둘(테마 막대 없음).
    const Vec2 after = bench.picker->ComputeDesiredSize(1);
    CHECK(after.x == before.x + 4 * 2 + 10);
    CHECK(after.y == before.y + 4 * 2 + 6 * 2 + 2 * 3);
    CHECK(bench.picker->ActiveArea()->GetGeometry().render.Apply({}).y == top + wide.padding);
    CHECK(bench.picker->Slider(ColorPickerChannel::Red)->BarBounds().min.x ==
          ColorSliderLabelWidth + 12);
    // 2행 막대 사이, 오른쪽 열 끝 = 견본 열 끝(내용 폭), 16진 상자는 열 오른쪽 끝이다.
    const auto left = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x;
    };
    const auto topOf = [](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).y;
    };
    const ColorSlider& red = *bench.picker->Slider(ColorPickerChannel::Red);
    const ColorSlider& green = *bench.picker->Slider(ColorPickerChannel::Green);
    const ColorSlider& hue = *bench.picker->Slider(ColorPickerChannel::Hue);
    CHECK(topOf(green) - topOf(red) == ColorSliderHorizontalSize.y + wide.sliderGap);
    const float areaLeft = left(*bench.picker->ActiveArea());
    const float contentRight =
        areaLeft + ColorPickerAreaSize.x + wide.columnGap + ColorPickerPreviewSize.x;
    CHECK(left(hue) + hue.GetGeometry().size.x == contentRight);
    CHECK(red.GetGeometry().size.x == hue.GetGeometry().size.x);
    CHECK(left(hue) - (left(red) + red.GetGeometry().size.x) == wide.rowGap);
    REQUIRE(bench.picker->HexBox());
    CHECK(left(*bench.picker->HexBox()) + bench.picker->HexBox()->GetGeometry().size.x ==
          contentRight);
    bench.app.Shutdown();

    // 사각형 모드의 막대 간격은 열 간격이다.
    auto square = SharedPtr<ColorSquare>::TryMake(allocator, allocator);
    REQUIRE(square);
    CHECK(square.Value()->ComputeDesiredSize(1).x ==
          ColorSquareSide + DefaultColorPickerStyle().columnGap + ColorSquareBarWidth);
    square.Value()->SetColorPickerStyle(wide);
    CHECK(square.Value()->ComputeDesiredSize(1).x ==
          ColorSquareSide + wide.columnGap + ColorSquareBarWidth);
}

} // namespace rocks::ui
