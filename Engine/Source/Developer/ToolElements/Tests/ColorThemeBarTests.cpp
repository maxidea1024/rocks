#include "ToolElementsTestShaper.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorDragOperation.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Colors/ColorThemeBar.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <ToolElements/Colors/EyeDropperButton.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/DragDecorator.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 테마 막대·입력 팝업 시험이다(Docs/Design/UiToolkit 25.7절 — UE SThemeColorBlocksBar·
// SColorThemesViewer·STextEntryPopup): 툴팁 숫자 자릿수(짝수 쪽 반올림), 칸 배치(콤보 두 칸·"+"·
// 견본·줄 바꿈·최근 색), 누르고 같은 견본에서 놓아야 고름, "+"로 지금 색 더하기, 오른쪽 클릭 메뉴
// (테마만), 레이블 입력(Enter 확정), 이름 바꾸기(빈 이름 오류·Esc 취소), 긴 이름 자르기, 견본
// 끌어 옮기기(29.6절 — 자리 표시·놓기·밖에 놓아 지우기·취소 되돌리기·최근 색 제외), 기본 끌기 장식.

namespace rocks::ui {

namespace {

constexpr float ThemeBarFontSize = 10.0f;
// 끌기 문턱(5)을 넘는 이동이다.
constexpr float ThemeBarDragStep = 10.0f;
// 막대 밖 창 안 점이다(막대 414×80 오른쪽 아래).
constexpr Vec2 ThemeBarOutsidePoint{460, 200};
constexpr Vec2 ThemeBarWindowSize{500, 300};

// 바깥 Overlay(메뉴 층) → 캔버스 → 막대다.
struct ThemeBarBench {
    explicit ThemeBarBench(Allocator& allocator) noexcept : store(allocator), app(allocator) {
    }

    Result<void> Build(Allocator& allocator) noexcept {
        auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = shaper ? SharedPtr<ColorThemeBar>::TryMake(allocator, allocator, shaper.Value(),
                                                               Platform{})
                           : Result<SharedPtr<ColorThemeBar>>::Failure(shaper.Error());
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        if (!made || !overlay || !canvas) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        bar = made.Value();
        root = overlay.Value();
        auto ready = bar->Initialize({.store = &store,
                                      .fontSize = ThemeBarFontSize,
                                      .onSelect = Delegate<void(LinearColor)>::CreateLambda(
                                          [this](LinearColor hsv) noexcept {
                                              ++selections;
                                              selected = hsv;
                                          }),
                                      .getActiveColor = Delegate<LinearColor()>::CreateLambda(
                                          [this]() noexcept { return active; })});
        if (ready) {
            ready = root->TryAddChild(canvas.Value());
        }

        if (ready) {
            ready = canvas.Value()->TryAddSlot(bar, {.offset = {0, 0, 414, 80}, .alignment = {}});
        }

        if (!ready) {
            return ready;
        }

        surface = canvas.Value();

        app.SetRoot(root);
        return Layout();
    }

    Result<void> Layout() noexcept {
        auto updated = app.UpdatePaintCache(Geometry::Root(ThemeBarWindowSize, {}), 1);
        return updated ? Result<void>::Success() : Result<void>::Failure(updated.Error());
    }

    Vec2 SwatchCenter(usize index) const noexcept {
        const Box2<float> bounds = bar->SwatchBounds(index);
        return bar->GetGeometry().render.Apply((bounds.min + bounds.max) * 0.5f);
    }

    void Click(Vec2 at, input::MouseButton button = input::MouseButton::Left) noexcept {
        (void)app.RoutePointer({.type = PointerEventType::Down, .position = at, .button = button});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = at, .button = button});
    }

    void Pointer(PointerEventType type, Vec2 at) noexcept {
        (void)app.RoutePointer({.type = type, .position = at});
    }

    // 견본을 누르고 문턱을 넘겨 끌기를 시작한 뒤 다시 그린다.
    bool StartDrag(usize index) noexcept {
        const Vec2 at = SwatchCenter(index);
        Pointer(PointerEventType::Down, at);
        Pointer(PointerEventType::Move, at + Vec2{ThemeBarDragStep, 0});
        return app.IsDragging(0) && static_cast<bool>(Layout());
    }

    void Type(StringView text) noexcept {
        for (usize i = 0; i < text.ByteCount(); ++i) {
            (void)app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])));
        }
    }

    ColorThemeStore store;
    Application app;
    SharedPtr<Overlay> root;
    SharedPtr<AnchorCanvas> surface;
    SharedPtr<ColorThemeBar> bar;
    LinearColor active{200, 1, 1, 1};
    LinearColor selected{};
    int selections = 0;
};

} // namespace

TEST(ToolElements_ColorToolTipNumberFollowsUeDigits) {
    char digits[ColorToolTipNumberCapacity] = {};
    // 최소 소수 자릿수 = max(0, 2 − PreRadix), 최대 3자리, 끝 0은 최소까지만 지운다.
    CHECK(WriteColorToolTipNumber(0.5f, digits) == "0.50");
    CHECK(WriteColorToolTipNumber(0.0f, digits) == "0.00");
    CHECK(WriteColorToolTipNumber(1.0f, digits) == "1.00");
    CHECK(WriteColorToolTipNumber(0.25f, digits) == "0.25");
    CHECK(WriteColorToolTipNumber(12.5f, digits) == "12.5");
    CHECK(WriteColorToolTipNumber(12.25f, digits) == "12.25");
    CHECK(WriteColorToolTipNumber(360.0f, digits) == "360");
    CHECK(WriteColorToolTipNumber(359.5f, digits) == "359.5");
    CHECK(WriteColorToolTipNumber(1234.5f, digits) == "1234.5");
    // 반올림은 짝수 쪽(UE HalfToEven): 0.0625 → 0.062, 0.1875 → 0.188. 0.9996 → 1.00(자리 올림).
    // 9.99999는 v + 1e-4 ≥ 10이라 PreRadix 1 — 최소 1자리다(UE와 같다).
    CHECK(WriteColorToolTipNumber(0.0625f, digits) == "0.062");
    CHECK(WriteColorToolTipNumber(0.1875f, digits) == "0.188");
    CHECK(WriteColorToolTipNumber(0.9996f, digits) == "1.00");
    CHECK(WriteColorToolTipNumber(9.99999f, digits) == "10.0");
    // 음수·비유한은 빈 글자다(UE는 음수를 비운다).
    CHECK(WriteColorToolTipNumber(-1.0f, digits).IsEmpty());
    CHECK(WriteColorToolTipNumber(platform::PlatformMath::Infinity<float>(), digits).IsEmpty());
}

TEST(ToolElements_ColorThemeBarLaysOutComboAddButtonAndSwatches) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.Build(allocator));
    // 빈 테마: 견본 없음, "+" 보임, 한 줄(24).
    CHECK(bench.bar->SwatchCount() == 0);
    CHECK(bench.bar->AddButton()->GetVisibility() == Visibility::Visible);
    CHECK(bench.bar->ComputeDesiredSize(1) == Vec2(414, 24));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(bench.store.AddColor({static_cast<float>(i * 30), 1, 1, 1}));
    }

    REQUIRE(bench.Layout());
    REQUIRE(bench.bar->SwatchCount() == 3);
    // 견본은 넷째 칸부터(콤보 두 칸 + "+")이고 칸 24 안에 22(테두리 1)다.
    CHECK(bench.bar->SwatchBounds(0).min == Vec2(3 * bench.bar->Pitch(), 0));
    CHECK(bench.bar->Swatch(0)->GetGeometry().size == Vec2(22, 22));
    CHECK(bench.bar->Swatch(0)->GetColor().r == 60);
    // 3 + 14 = 17칸이면 두 줄(26 + 24)이다.
    for (int i = 0; i < 11; ++i) {
        REQUIRE(bench.store.AddColor({static_cast<float>(100 + i), 1, 1, 1}));
    }

    REQUIRE(bench.Layout());
    CHECK(bench.bar->SwatchCount() == 14);
    CHECK(bench.bar->ComputeDesiredSize(1).y == 50);
    CHECK(bench.bar->SwatchBounds(13).min == Vec2(0, bench.bar->Pitch()));
    // 최근 색: "+" 없음, 견본은 셋째 칸부터다.
    REQUIRE(bench.store.AddRecent({10, 1, 1, 1}));
    REQUIRE(bench.store.SelectTheme({}));
    REQUIRE(bench.Layout());
    CHECK(bench.bar->AddButton()->GetVisibility() == Visibility::Collapsed);
    REQUIRE(bench.bar->SwatchCount() == 1);
    CHECK(bench.bar->SwatchBounds(0).min == Vec2(2 * bench.bar->Pitch(), 0));
    bench.app.Shutdown();
}

TEST(ToolElements_ColorThemeBarSelectsOnReleaseAndAddsTheActiveColor) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.store.AddColor({0, 1, 1, 1}));
    REQUIRE(bench.store.AddColor({120, 1, 1, 0.5f}));
    REQUIRE(bench.Build(allocator));
    // 누르고 같은 견본에서 놓으면 고른다(맨 앞이 가장 최근 — 120).
    bench.Click(bench.SwatchCenter(0));
    CHECK(bench.selections == 1 && bench.selected.r == 120 && bench.selected.a == 0.5f);
    // 다른 견본에서 놓으면 고르지 않는다.
    (void)bench.app.RoutePointer(
        {.type = PointerEventType::Down, .position = bench.SwatchCenter(0)});
    (void)bench.app.RoutePointer({.type = PointerEventType::Up, .position = bench.SwatchCenter(1)});
    CHECK(bench.selections == 1);
    // "+"는 지금 색을 맨 앞에 더하고 막대가 다시 그린다. 같은 색을 다시 누르면 더하지 않는다.
    const Geometry& add = bench.bar->AddButton()->GetGeometry();
    const Vec2 addCenter = add.render.Apply(add.size * 0.5f);
    bench.Click(addCenter);
    REQUIRE(bench.Layout());
    REQUIRE(bench.bar->SwatchCount() == 3);
    CHECK(bench.bar->Swatch(0)->GetColor().r == 200);
    bench.Click(addCenter);
    CHECK(bench.store.Theme(0).colors.Size() == 3);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorThemeBarMenuLabelAndRenamePopups) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.store.AddColor({0, 1, 1, 1}));
    REQUIRE(bench.store.AddColor({120, 1, 1, 1}));
    REQUIRE(bench.Build(allocator));
    // 오른쪽 클릭은 견본 메뉴를 연다.
    bench.Click(bench.SwatchCenter(1), input::MouseButton::Right);
    CHECK(bench.bar->IsSwatchMenuOpen() && bench.selections == 0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.bar->IsSwatchMenuOpen());

    // 레이블: 상자가 초점을 받고 전체 선택이므로 입력이 바꾸고 Enter가 확정해 닫는다.
    REQUIRE(bench.store.SetColorLabel(0, 1, "Old"));
    REQUIRE(bench.bar->BeginSetLabel(1));
    REQUIRE(bench.Layout());
    REQUIRE(bench.bar->EntryPopup());
    CHECK(bench.bar->EntryPopup()->Box()->Editor().GetText() == "Old");
    bench.Type("Red");
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(bench.store.Theme(0).colors[1].label.View() == "Red");
    CHECK(!bench.bar->EntryPopup());

    // 이름 바꾸기: 빈 이름은 오류이고 닫지 않는다. Esc는 바꾸지 않고 닫는다.
    REQUIRE(bench.bar->BeginRenameTheme());
    REQUIRE(bench.Layout());
    REQUIRE(bench.bar->EntryPopup());
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(bench.bar->EntryPopup());
    // 검사기 오류는 Loc 문구 Text이고 상자에 보인다. 받아들일 글자를 치면 지워진다.
    CHECK(bench.bar->EntryPopup()->ErrorText().SourcePattern() == "A theme name cannot be empty");
    CHECK(bench.bar->EntryPopup()->Box()->HasError());
    bench.Type("W");
    CHECK(bench.bar->EntryPopup()->ErrorText().IsEmpty());
    CHECK(!bench.bar->EntryPopup()->Box()->HasError());
    CHECK(bench.store.Theme(0).name.View() == DefaultColorThemeName);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.bar->EntryPopup());
    CHECK(bench.store.Theme(0).name.View() == DefaultColorThemeName);
    REQUIRE(bench.bar->BeginRenameTheme());
    REQUIRE(bench.Layout());
    bench.Type("Warm");
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    CHECK(bench.store.Theme(0).name.View() == "Warm" && !bench.bar->EntryPopup());

    // 최근 색은 오른쪽 클릭 메뉴·레이블 입력이 없다.
    REQUIRE(bench.store.AddRecent({30, 1, 1, 1}));
    REQUIRE(bench.store.SelectTheme({}));
    REQUIRE(bench.Layout());
    bench.Click(bench.SwatchCenter(0), input::MouseButton::Right);
    CHECK(!bench.bar->IsSwatchMenuOpen());
    CHECK(bench.bar->BeginSetLabel(0).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.bar->BeginRenameTheme().Error() == ErrorCode::InvalidArgument);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorThemeStoreFitsLongNamesInCodePoints) {
    SystemAllocator allocator;
    ColorThemeStore store(allocator);
    // 한도는 코드 포인트다 — 한글 128자(384 byte)는 받고 129자는 거부한다.
    StringBuilder<> korean(allocator);
    for (usize i = 0; i < MaxThemeNameLength; ++i) {
        REQUIRE(korean.TryAppend("가"));
    }

    CHECK(IsValidColorThemeName(korean.View()));
    REQUIRE(store.RenameTheme(0, korean.View()));
    REQUIRE(korean.TryAppend("가"));
    CHECK(!IsValidColorThemeName(korean.View()));
    // 128자 이름의 복제는 " Copy"가 들어가게 앞에서 자르고, 저장 파일을 다시 읽을 수 있다.
    auto copy = store.DuplicateTheme(0);
    REQUIRE(copy);
    const StringView name = store.Theme(copy.Value()).name.View();
    CHECK(name.TryCountCodePoints().Value() == MaxThemeNameLength);
    CHECK(name.EndsWith(ColorThemeCopySuffix));
    String text(allocator);
    REQUIRE(store.Serialize(text));
    ColorThemeStore loaded(allocator);
    REQUIRE(loaded.Deserialize(text.View()));
    CHECK(loaded.ThemeCount() == 2);
}

// 테마 견본 끌기: 시작 때 그 자리에서 빠지고, 막대 위에서는 놓을 자리가 비며, 놓으면 그 칸에
// 레이블과 함께 들어간다. 밖에 놓으면 지워지고, 취소(Escape)는 원래 자리로 되돌린다. 최근 색은 끌지
// 않는다.
TEST(ToolElements_ColorThemeBarDragMovesSwatches) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.Build(allocator));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(bench.store.AddColor({static_cast<float>(i * 30), 1, 1, 1}));
    }

    // 견본 순서는 60, 30, 0(맨 앞에 더한다)이다.
    REQUIRE(bench.store.SetColorLabel(0, 0, "first"));
    REQUIRE(bench.Layout());
    const Vec2 last = bench.SwatchCenter(2);
    REQUIRE(bench.StartDrag(0));
    CHECK(bench.store.Theme(0).colors.Size() == 2);
    bench.Pointer(PointerEventType::Move, last);
    REQUIRE(bench.bar->DropPlaceholder());
    CHECK(bench.bar->DropPlaceholder().Value() == 2);
    REQUIRE(bench.Layout());
    // 자리 표시 앞 견본은 그대로, 자리는 비어 있다.
    CHECK(bench.bar->SwatchBounds(1).min == Vec2(4 * bench.bar->Pitch(), 0));
    bench.Pointer(PointerEventType::Up, last);
    CHECK(!bench.app.IsDragging(0) && !bench.bar->DropPlaceholder());
    const auto& moved = bench.store.Theme(0).colors;
    REQUIRE(moved.Size() == 3);
    CHECK(moved[0].hsv.r == 30 && moved[1].hsv.r == 0);
    CHECK(moved[2].hsv.r == 60 && moved[2].label.View() == "first");

    // 막대 밖에 놓으면 지운다(UE 휴지통).
    REQUIRE(bench.Layout());
    REQUIRE(bench.StartDrag(0));
    bench.Pointer(PointerEventType::Move, ThemeBarOutsidePoint);
    bench.Pointer(PointerEventType::Up, ThemeBarOutsidePoint);
    CHECK(bench.store.Theme(0).colors.Size() == 2 && bench.store.Theme(0).colors[0].hsv.r == 0);

    // 취소는 원래 자리로 되돌린다.
    REQUIRE(bench.Layout());
    REQUIRE(bench.StartDrag(1));
    CHECK(bench.store.Theme(0).colors.Size() == 1);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.store.Theme(0).colors.Size() == 2);
    CHECK(bench.store.Theme(0).colors[1].hsv.r == 60 &&
          bench.store.Theme(0).colors[1].label.View() == "first");

    // 최근 색은 끌지 않는다.
    REQUIRE(bench.store.AddRecent({10, 1, 1, 1}));
    REQUIRE(bench.store.SelectTheme({}));
    REQUIRE(bench.Layout());
    CHECK(!bench.StartDrag(0));
    bench.Pointer(PointerEventType::Up, bench.SwatchCenter(0));
}

// 기본 끌기 장식: 아이콘 + 글자, 바꾸기, 아이콘 접기.
TEST(ToolElements_DragDecoratorShowsIconAndText) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<DragDecorator>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(made);
    DragDecorator& decorator = *made.Value();
    CHECK(decorator.SetText(Text::FromValue("x")).Error() == ErrorCode::NotReady);
    CHECK(decorator.Initialize({.text = Text::FromValue("Move"), .fontSize = 0}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(decorator.Initialize(
        {.text = Text::FromValue("Move"), .icon = icons::MenuCheck, .fontSize = 10}));
    CHECK(decorator.Initialize({.fontSize = 10}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(decorator.Prepass(1));
    const Vec2 withIcon = decorator.GetDesiredSize();
    // 글자 4자(8 px) + 아이콘 16 + 간격 3 + 테두리 여백이다.
    CHECK(withIcon.x >=
          4 * 8 + DragDecoratorIconSize.x + DefaultMetricValue(DragDecoratorIconGapMetric));
    REQUIRE(decorator.SetText(Text::FromValue("Copy!")));
    REQUIRE(decorator.SetIcon({}));
    CHECK(decorator.GetText() == "Copy!" && !decorator.GetIcon());
    REQUIRE(decorator.Prepass(1));
    CHECK(decorator.GetDesiredSize().x < withIcon.x + 8);
}

// "+" 칸에 놓으면 지운다. 끌기 중 원래 테마가 지워지면 취소해도 되돌리지 않는다(경고).
TEST(ToolElements_ColorThemeBarDragDeleteAndThemeLoss) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.Build(allocator));
    for (int i = 0; i < 3; ++i) {
        REQUIRE(bench.store.AddColor({static_cast<float>(i * 30), 1, 1, 1}));
    }

    REQUIRE(bench.Layout());
    const Vec2 addCell = bench.bar->GetGeometry().render.Apply(
        {bench.bar->Pitch() * ThemeBarComboCells + ThemeBarCellSize * 0.5f,
         ThemeBarCellSize * 0.5f});
    REQUIRE(bench.StartDrag(0));
    bench.Pointer(PointerEventType::Move, addCell);
    CHECK(!bench.bar->DropPlaceholder());
    bench.Pointer(PointerEventType::Up, addCell);
    CHECK(bench.store.Theme(0).colors.Size() == 2);

    REQUIRE(bench.Layout());
    REQUIRE(bench.StartDrag(0));
    bench.Pointer(PointerEventType::Move, bench.SwatchCenter(0));
    REQUIRE(bench.store.DeleteTheme(0));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.app.IsDragging(0));
    REQUIRE(bench.Layout());
    CHECK(!bench.bar->DropPlaceholder());
}

// 다른 막대(다른 저장소)에서 끈 색도 받는다 — 받은 쪽에 들어가고 보낸 쪽에서는 빠진다.
TEST(ToolElements_ColorThemeBarAcceptsOtherSource) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.store.AddColor({10, 1, 1, 1}));
    ColorThemeStore other(allocator);
    REQUIRE(other.SelectTheme(0));
    REQUIRE(other.AddColor({200, 1, 1, 1}));
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<ColorThemeBar>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made && made.Value()->Initialize({.store = &other, .fontSize = ThemeBarFontSize}));
    REQUIRE(
        bench.surface->TryAddSlot(made.Value(), {.offset = {0, 150, 414, 80}, .alignment = {}}));
    REQUIRE(bench.Layout());
    ColorThemeBar& source = *made.Value();
    const Box2<float> bounds = source.SwatchBounds(0);
    const Vec2 from = source.GetGeometry().render.Apply((bounds.min + bounds.max) * 0.5f);
    bench.Pointer(PointerEventType::Down, from);
    bench.Pointer(PointerEventType::Move, from + Vec2{ThemeBarDragStep, 0});
    REQUIRE(bench.app.IsDragging(0));
    REQUIRE(bench.Layout());
    const Vec2 target = bench.SwatchCenter(0);
    bench.Pointer(PointerEventType::Move, target);
    bench.Pointer(PointerEventType::Up, target);
    REQUIRE(bench.store.Theme(0).colors.Size() == 2);
    CHECK(bench.store.Theme(0).colors[0].hsv.r == 200 && other.Theme(0).colors.IsEmpty());
}

// 끌기 중 막대가 사라지면 끝 통지를 떼고(경고) 취소해도 되돌리지 않는다.
TEST(ToolElements_ColorThemeBarDestroyedDuringDrag) {
    SystemAllocator allocator;
    ThemeBarBench bench(allocator);
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.store.AddColor({10, 1, 1, 1}));
    REQUIRE(bench.store.AddColor({20, 1, 1, 1}));
    REQUIRE(bench.Layout());
    REQUIRE(bench.StartDrag(0));
    REQUIRE(bench.surface->RemoveChild(*bench.bar));
    bench.bar.Reset();
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(!bench.app.IsDragging(0) && bench.store.Theme(0).colors.Size() == 1);
}

// 테마 막대·색 선택기 버튼·스포이드·색 끌기 장식은 활성 "ColorPicker" 항목을 따른다
// (Docs/Design/UiToolkit 42.7절 UWS4b2): 칸 사이·견본 반경·"+"·콤보 여백, 선택기 버튼
// 여백·반경(견본은 동심 반경), 스포이드 여백, 넘긴 스타일의 끌기 장식 견본 반경.
TEST(ToolElements_ColorThemeBarAndButtonsFollowTheme) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(registry && shaper);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ColorPickerStyle>(ColorPickerStyleName));
    ThemeBarBench bench(allocator);
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.store.SelectTheme(0));
    REQUIRE(bench.store.AddColor({30, 1, 1, 1}));
    REQUIRE(bench.Build(allocator));
    auto picker =
        SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    auto dropper = SharedPtr<EyeDropperButton>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(picker && dropper);
    REQUIRE(picker.Value()->Initialize(ThemeBarFontSize));
    REQUIRE(dropper.Value()->Initialize());
    REQUIRE(
        bench.surface->TryAddSlot(picker.Value(), {.offset = {0, 100, 80, 24}, .alignment = {}}));
    REQUIRE(bench.surface->TryAddSlot(dropper.Value(),
                                      {.offset = {100, 100, 24, 25}, .alignment = {}}));
    REQUIRE(bench.Layout());
    ColorThemeBar& bar = *bench.bar;
    const ColorPickerStyle& look = DefaultColorPickerStyle();
    const auto findSwatch = [](Element& root) noexcept -> ColorBlock* {
        for (usize i = 0; i < root.ChildCount(); ++i) {
            Element* child = root.ChildAt(i);
            if (auto* block = ElementCast<ColorBlock>(child)) {
                return block;
            }

            for (usize j = 0; child && j < child->ChildCount(); ++j) {
                if (auto* block = ElementCast<ColorBlock>(child->ChildAt(j))) {
                    return block;
                }
            }
        }

        return nullptr;
    };
    // 툴팁은 칸이 깊다 — 끝까지 찾는다.
    const auto findDeep = [](Element& root) noexcept -> ColorBlock* {
        Element* stack[16] = {&root};
        usize count = 1;
        while (count > 0) {
            Element* element = stack[--count];
            if (auto* block = ElementCast<ColorBlock>(element)) {
                return block;
            }

            for (usize i = 0; i < element->ChildCount() && count < 16; ++i) {
                stack[count++] = element->ChildAt(i);
            }
        }

        return nullptr;
    };
    ColorBlock* pickerSwatch = findSwatch(*picker.Value());
    REQUIRE(pickerSwatch);
    CHECK(bar.Pitch() == ThemeBarCellSize + look.themeSwatchGap);
    const float widthBefore = bar.ComputeDesiredSize(1).x;
    CHECK(bar.Swatch(0)->GetCornerRadius() == Vec4(4, 4, 4, 4));
    CHECK(bar.AddButton()->GetContentPadding() == Vec4(4, 4, 4, 4));
    CHECK(bar.ThemeCombo()->GetContentPadding() == look.themeComboPadding);
    CHECK(picker.Value()->GetStyle().normalPadding == Vec4(2, 2, 2, 2));
    CHECK(pickerSwatch->GetCornerRadius() == Vec4(2, 2, 2, 2));
    CHECK(dropper.Value()->GetContentPadding() == look.eyeDropperPadding);

    ColorPickerStyle wide = *core->Find<ColorPickerStyle>(ColorPickerStyleName);
    wide.themeSwatchGap += 2;
    wide.themeSwatchRadius += 1;
    wide.themeAddButtonPadding += 1;
    wide.themeComboPadding = {8, 5, 5, 5};
    wide.pickerButtonPadding += 1;
    wide.pickerButtonRadius += 3;
    wide.eyeDropperPadding = {4, 4, 4, 4};
    REQUIRE(core->Set<ColorPickerStyle>(ColorPickerStyleName, wide));
    REQUIRE(bench.Layout());
    // 사이 15곳이 2씩 넓어지고, 첫 견본(넷째 칸)은 칸 간격 셋만큼 간다.
    CHECK(bar.Pitch() == ThemeBarCellSize + wide.themeSwatchGap);
    CHECK(bar.ComputeDesiredSize(1).x == widthBefore + 2 * 15);
    CHECK(bar.SwatchBounds(0).min == Vec2(3 * bar.Pitch(), 0));
    CHECK(bar.Swatch(0)->GetCornerRadius() == Vec4(5, 5, 5, 5));
    CHECK(bar.AddButton()->GetContentPadding() == Vec4(5, 5, 5, 5));
    CHECK(bar.ThemeCombo()->GetContentPadding() == Vec4(8, 5, 5, 5));
    // 선택기 버튼: 여백 3·바깥 반경 7, 견본은 동심 반경 4다.
    const ButtonStyle& button = picker.Value()->GetStyle();
    CHECK(button.normalPadding == Vec4(3, 3, 3, 3) && button.pressedPadding == Vec4(3, 3, 3, 3));
    CHECK(button.normal == StyleBrush::RoundedBox(ThemeSlot::Input, 7, ThemeSlot::InputOutline,
                                                  ColorPickerButtonOutlineWidth));
    CHECK(pickerSwatch->GetCornerRadius() == Vec4(4, 4, 4, 4));
    CHECK(dropper.Value()->GetContentPadding() == Vec4(4, 4, 4, 4));

    // 테마 견본 툴팁: 칸 여백(themeToolTipPadding)과 수치 줄 여백(themeToolTipLinePadding)이다.
    wide.themeToolTipPadding = 5;
    wide.themeToolTipLinePadding = 6;
    REQUIRE(core->Set<ColorPickerStyle>(ColorPickerStyleName, wide));
    REQUIRE(bench.Layout());
    auto tip = bar.Swatch(0)->MakeToolTip();
    REQUIRE(tip);
    ColorBlock* tipSwatch = findDeep(*tip.Value());
    REQUIRE(tipSwatch && tipSwatch->Parent());
    auto* column = ElementCast<StackPanel>(tipSwatch->Parent());
    REQUIRE(column && column->ChildCount() >= 2);
    REQUIRE(column->FindSlotLayout(*tipSwatch));
    CHECK(column->FindSlotLayout(*tipSwatch)->before == 5.0f);
    Element* values = column->ChildAt(1);
    REQUIRE(values && values->ChildCount() > 0);
    auto* left = ElementCast<StackPanel>(values->ChildAt(0));
    REQUIRE(left && left->ChildCount() > 0);
    REQUIRE(left->FindSlotLayout(*left->ChildAt(0)));
    CHECK(left->FindSlotLayout(*left->ChildAt(0))->before == 6.0f);

    // 막대에서 시작한 끌기의 장식은 막대의 테마 값(견본 반경 5)을 쓴다.
    REQUIRE(bench.StartDrag(0));
    auto* active = DragOperationCast<ColorDragOperation>(bench.app.ActiveDrag(0));
    REQUIRE(active);
    auto barDecorator = active->MakeDecorator(allocator);
    REQUIRE(barDecorator);
    ColorBlock* barDragSwatch = findSwatch(*barDecorator.Value());
    REQUIRE(barDragSwatch);
    CHECK(barDragSwatch->GetCornerRadius() == Vec4(5, 5, 5, 5));

    // 끌기 장식은 넘긴 스타일의 견본 반경을 쓴다(null이면 기본 4).
    auto drag = SharedPtr<ColorDragOperation>::TryMake(allocator, allocator);
    REQUIRE(drag);
    REQUIRE(drag.Value()->Initialize({.hsv = {30, 1, 1, 1}, .style = &wide}));
    auto decorator = drag.Value()->MakeDecorator(allocator);
    REQUIRE(decorator);
    ColorBlock* dragSwatch = findSwatch(*decorator.Value());
    REQUIRE(dragSwatch);
    CHECK(dragSwatch->GetCornerRadius() == Vec4(5, 5, 5, 5));
    auto plain = SharedPtr<ColorDragOperation>::TryMake(allocator, allocator);
    REQUIRE(plain);
    REQUIRE(plain.Value()->Initialize({.hsv = {30, 1, 1, 1}}));
    auto plainDecorator = plain.Value()->MakeDecorator(allocator);
    REQUIRE(plainDecorator);
    ColorBlock* plainSwatch = findSwatch(*plainDecorator.Value());
    REQUIRE(plainSwatch);
    CHECK(plainSwatch->GetCornerRadius() == Vec4(4, 4, 4, 4));
    bench.app.Shutdown();
}

} // namespace rocks::ui
