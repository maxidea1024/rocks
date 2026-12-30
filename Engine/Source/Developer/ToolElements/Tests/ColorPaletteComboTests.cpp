#include "ToolElementsTestShaper.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Colors/ColorPaletteCombo.h>
#include <ToolElements/Colors/ColorPaletteGrid.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <Localization/CodeTextId.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// 정해진 색 콤보 시험이다(Docs/Design/UiToolkit 25.9절 — Rocks 추가): 묶음 표(Accent·Status·Base·
// User, 내부 slot 제외)·앱 팔레트 묶음 순서·최근 색·"More...", 격자 배치, 방향키(묶음을 넘는 위·
// 아래)·Home·End·글자 찾기·Enter, 콤보 고르기(테마 slot ColorRef·이름 표시), "More..." → 고급
// 선택기(반영은 출처 Picker, 취소는 앞 값).

namespace rocks::ui {

namespace {

constexpr float PaletteTestFontSize = 10.0f;
// 테마 slot 칸 수(12 + 7 + 8 + 16)다.
constexpr usize PaletteSlotCells = 43;

// 묶음이 섞인 팔레트다(Brand: A·C, Warm: B).
Result<void> MakeTestPalette(Allocator& allocator, Array<ColorPaletteEntry>& out) noexcept {
    const char* const names[] = {"A", "B", "C"};
    const char* const groups[] = {"Brand", "Warm", "Brand"};
    for (usize i = 0; i < 3; ++i) {
        ColorPaletteEntry entry(allocator);
        entry.color = {static_cast<float>(i) * 0.25f, 0.5f, 0.5f, 1};
        if (!entry.name.TryAssign(names[i]) || !entry.group.TryAssign(groups[i]) ||
            !out.TryPushBack(Move(entry))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

KeyReply PressPaletteKey(ColorPaletteGrid& grid, input::Key key) noexcept {
    const input::InputEvent event = input::InputEvent::KeyDown(key);
    return grid.OnKeyEvent({.user = 0, .input = event});
}

KeyReply TypePaletteText(ColorPaletteGrid& grid, uint32 value) noexcept {
    const input::InputEvent event = input::InputEvent::Text(value);
    return grid.OnKeyEvent({.user = 0, .input = event});
}

} // namespace

TEST(ToolElements_ColorPaletteGridGroupsSlotsPaletteAndRecents) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    Array<ColorPaletteEntry> palette(allocator);
    REQUIRE(MakeTestPalette(allocator, palette));
    ColorThemeStore themes(allocator);
    REQUIRE(themes.AddRecent({0, 1, 1, 1}));
    REQUIRE(themes.AddRecent({120, 1, 1, 1}));
    auto grid = SharedPtr<ColorPaletteGrid>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(grid);
    REQUIRE(grid.Value()->Initialize(
        {.theme = &DefaultThemeColors(),
         .palette = Span<const ColorPaletteEntry>(palette.Data(), palette.Size()),
         .themes = &themes,
         .fontSize = PaletteTestFontSize}));
    ColorPaletteGrid& g = *grid.Value();
    // 묶음: Accent·Status·Base·User·Brand·Warm·Recent. 칸: slot 43 + 팔레트 3 + 최근 2 + More.
    CHECK(g.SectionCount() == 7);
    REQUIRE(g.CellCount() == PaletteSlotCells + 3 + 2 + 1);
    CHECK(g.CellName(0) == "AccentBlue" && g.CellName(11) == "AccentFolder");
    CHECK(g.CellName(12) == "Primary" && g.CellName(19) == "Black" && g.CellName(27) == "User1");
    // 내부용 slot은 없다.
    for (usize i = 0; i < g.CellCount(); ++i) {
        CHECK(g.CellName(i) != "Hover" && g.CellName(i) != "SelectInactive");
    }

    const ColorPaletteChoice accent = g.CellChoice(0);
    CHECK(accent.source == ColorPaletteSource::ThemeSlot && accent.slot == ThemeSlot::AccentBlue);
    CHECK(accent.ref == ColorRef::FromTheme(ThemeSlot::AccentBlue));
    CHECK(accent.color == DefaultThemeColors().Get(ThemeSlot::AccentBlue));
    // 팔레트는 묶음이 처음 나온 순서(Brand: A·C, Warm: B), 번호는 팔레트 번호다.
    CHECK(g.CellName(PaletteSlotCells) == "A" && g.CellName(PaletteSlotCells + 1) == "C");
    CHECK(g.CellChoice(PaletteSlotCells + 1).index == 2);
    CHECK(g.CellName(PaletteSlotCells + 2) == "B");
    // 최근 색은 16진 이름(맨 앞이 가장 최근 — 초록)이고 마지막은 More...다.
    const ColorPaletteChoice recent = g.CellChoice(PaletteSlotCells + 3);
    CHECK(recent.source == ColorPaletteSource::Recent && recent.index == 0);
    CHECK(recent.color == HsvToLinearColor({120, 1, 1, 1}));
    CHECK(g.CellName(PaletteSlotCells + 3) == "00FF00FF");
    CHECK(g.CellName(g.CellCount() - 1) == "More...");
    // 배치: 8열, 칸 24 — 아홉째 accent는 다음 줄 첫 칸이다.
    const ColorPickerStyle& look = DefaultColorPickerStyle();
    const float pitch = PaletteSwatchSize + look.paletteSwatchGap;
    CHECK(pitch == 24.0f);
    CHECK(g.CellBounds(0).min.x == look.palettePadding);
    CHECK(g.CellBounds(8).min == Vec2(look.palettePadding, g.CellBounds(0).min.y + pitch));
    CHECK(g.CellBounds(0).max - g.CellBounds(0).min == Vec2(PaletteSwatchSize, PaletteSwatchSize));
    CHECK(g.ComputeDesiredSize(1).x == pitch * 8 - 4 + look.palettePadding * 2);
}

TEST(ToolElements_ColorPaletteGridMovesByKeysAndFindsByText) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto grid = SharedPtr<ColorPaletteGrid>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(grid);
    ColorPaletteChoice chosen;
    int choices = 0;
    int mores = 0;
    REQUIRE(grid.Value()->Initialize(
        {.theme = &DefaultThemeColors(),
         .fontSize = PaletteTestFontSize,
         .onChosen = Delegate<void(const ColorPaletteChoice&)>::CreateLambda(
             [&](const ColorPaletteChoice& choice) noexcept {
                 chosen = choice;
                 ++choices;
             }),
         .onMore = Delegate<void()>::CreateLambda([&]() noexcept { ++mores; })}));
    ColorPaletteGrid& g = *grid.Value();
    CHECK(g.SupportsKeyboardFocus() && g.Highlighted() == 0);
    // 왼쪽·오른쪽은 칸 순서, 위·아래는 가까운 열(묶음을 넘는다).
    CHECK(PressPaletteKey(g, input::Key::Right).IsHandled() && g.Highlighted() == 1);
    (void)PressPaletteKey(g, input::Key::Down);
    CHECK(g.Highlighted() == 9);
    (void)PressPaletteKey(g, input::Key::Down);
    CHECK(g.Highlighted() == 13);
    (void)PressPaletteKey(g, input::Key::Up);
    CHECK(g.Highlighted() == 9);
    (void)PressPaletteKey(g, input::Key::Up);
    (void)PressPaletteKey(g, input::Key::Left);
    (void)PressPaletteKey(g, input::Key::Left);
    CHECK(g.Highlighted() == 0);
    (void)PressPaletteKey(g, input::Key::End);
    CHECK(g.Highlighted() == g.CellCount() - 1);
    (void)PressPaletteKey(g, input::Key::Home);
    // 글자 찾기: "w" → Warning, 이어서 "wh" → White(Base).
    CHECK(TypePaletteText(g, U'w').IsHandled() && g.CellName(g.Highlighted()) == "Warning");
    (void)TypePaletteText(g, U'h');
    CHECK(g.CellName(g.Highlighted()) == "White");
    // Enter는 고른다.
    (void)PressPaletteKey(g, input::Key::Enter);
    CHECK(choices == 1 && chosen.slot == ThemeSlot::White);
    // More...는 따로 알린다.
    (void)PressPaletteKey(g, input::Key::End);
    (void)PressPaletteKey(g, input::Key::Enter);
    CHECK(mores == 1 && choices == 1);
}

TEST(ToolElements_ColorPaletteComboChoosesAndOpensThePickerFromMore) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto combo = shaper ? SharedPtr<ColorPaletteCombo>::TryMake(allocator, allocator,
                                                                shaper.Value(), Platform{})
                        : Result<SharedPtr<ColorPaletteCombo>>::Failure(shaper.Error());
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(combo && root && canvas);
    ColorPaletteCombo& c = *combo.Value();
    REQUIRE(c.Initialize(PaletteTestFontSize));
    ColorPaletteChoice chosen;
    int choices = 0;
    c.SetOnChosen(Delegate<void(const ColorPaletteChoice&)>::CreateLambda(
        [&](const ColorPaletteChoice& choice) noexcept {
            chosen = choice;
            ++choices;
        }));
    REQUIRE(root.Value()->TryAddChild(canvas.Value()));
    REQUIRE(
        canvas.Value()->TryAddSlot(combo.Value(), {.offset = {10, 10, 140, 24}, .alignment = {}}));
    Application app(allocator);
    app.SetRoot(root.Value());
    const auto layout = [&]() noexcept {
        return app.UpdatePaintCache(Geometry::Root({600, 900}, {}), 1);
    };
    REQUIRE(layout());
    // 처음 값은 흰색(16진 이름)이다.
    CHECK(c.DisplayName() == "#FFFFFFFF");
    // 펼침에서 첫 견본(AccentBlue)을 누르면 닫고 알린다 — 테마 slot ColorRef와 이름.
    REQUIRE(c.Open());
    REQUIRE(layout());
    REQUIRE(c.Grid());
    const Box2<float> first = c.Grid()->CellBounds(0);
    const Vec2 at = c.Grid()->GetGeometry().render.Apply((first.min + first.max) * 0.5f);
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = at}));
    REQUIRE(app.RoutePointer({.type = PointerEventType::Up, .position = at}));
    CHECK(!c.IsOpen() && choices == 1);
    CHECK(chosen.ref == ColorRef::FromTheme(ThemeSlot::AccentBlue));
    CHECK(c.DisplayName() == "AccentBlue");
    // More...: 키보드로 고르면 같은 버튼에 고급 선택기가 열린다. 취소는 앞 값(AccentBlue)이다.
    REQUIRE(c.OpenFocused());
    REQUIRE(layout());
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::End)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(layout());
    REQUIRE(c.Picker());
    CHECK(!c.Grid());
    c.Picker()->Cancel();
    CHECK(!c.IsOpen() && chosen.source == ColorPaletteSource::ThemeSlot);
    CHECK(c.Choice().slot == ThemeSlot::AccentBlue);
    // 다시 More... → 확인은 출처 Picker로 알리고 이름은 16진이다.
    REQUIRE(c.OpenFocused());
    REQUIRE(layout());
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::End)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter)));
    REQUIRE(layout());
    REQUIRE(c.Picker());
    c.Picker()->Ok();
    CHECK(!c.IsOpen() && chosen.source == ColorPaletteSource::Picker);
    CHECK(c.DisplayName().StartsWith("#"));
    app.Shutdown();
}

// 정해진 색 격자·콤보 여백은 활성 "ColorPicker" 항목을 따른다(Docs/Design/UiToolkit 42.7절
// UWS4b1): 격자 여백·견본 사이·머리글 아래·묶음 사이를 늘리면 칸 자리와 원하는 크기가 따르고, 콤보
// 칸 사이를 늘리면 버튼 폭이 사이 둘만큼 넓어진다.
TEST(ToolElements_ColorPaletteLayoutFollowsTheme) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(shaper && registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ColorPickerStyle>(ColorPickerStyleName));
    auto grid = SharedPtr<ColorPaletteGrid>::TryMake(allocator, allocator, shaper.Value());
    auto combo =
        SharedPtr<ColorPaletteCombo>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(grid && combo && root);
    REQUIRE(grid.Value()->Initialize(
        {.theme = &DefaultThemeColors(), .fontSize = PaletteTestFontSize}));
    REQUIRE(combo.Value()->Initialize(PaletteTestFontSize));
    REQUIRE(root.Value()->TryAddChild(grid.Value()));
    REQUIRE(root.Value()->TryAddChild(combo.Value()));
    Application app(allocator);
    app.SetStyleRegistry(registry.Value());
    REQUIRE(app.SetAppStyle(CoreStyleName));
    app.SetRoot(root.Value());
    const Geometry viewport = Geometry::Root({400, 600}, {});
    REQUIRE(app.PrepareLayout(viewport, 1));
    ColorPaletteGrid& g = *grid.Value();
    const ColorPickerStyle& look = DefaultColorPickerStyle();
    const Vec2 gridBefore = g.ComputeDesiredSize(1);
    const Box2<float> secondRow = g.CellBounds(8);
    REQUIRE(g.SectionCount() >= 2);
    const usize secondSection = g.SectionFirst(1);
    const float secondSectionY = g.CellBounds(secondSection).min.y;
    const float comboBefore = combo.Value()->GetDesiredSize().x;

    ColorPickerStyle wide = *core->Find<ColorPickerStyle>(ColorPickerStyleName);
    wide.palettePadding += 2;
    wide.paletteSwatchGap += 2;
    wide.paletteHeaderGap += 3;
    wide.paletteSectionGap += 1;
    wide.paletteComboGap += 4;
    REQUIRE(core->Set<ColorPickerStyle>(ColorPickerStyleName, wide));
    REQUIRE(app.PrepareLayout(viewport, 1));
    // 폭: 여백 둘 + 견본 사이 일곱. 첫 묶음 둘째 줄은 여백·머리글 아래·칸 간격이 늘어난 만큼
    // 내려간다.
    CHECK(g.ComputeDesiredSize(1).x == gridBefore.x + 2 * 2 + 2 * 7);
    CHECK(g.CellBounds(0).min.x == wide.palettePadding);
    CHECK(g.CellBounds(8).min.x == wide.palettePadding);
    CHECK(g.CellBounds(8).min.y == secondRow.min.y + 2 + 3 + 2);
    CHECK(g.ComputeDesiredSize(1).y > gridBefore.y);
    // 둘째 묶음 첫 칸: 여백 +2, 머리글 아래 둘 +3 × 2, 첫 묶음 줄 사이 +2 × (줄 − 1), 묶음 사이 +1.
    const usize firstRows = (secondSection + 7) / 8;
    CHECK(g.CellBounds(secondSection).min.y ==
          secondSectionY + 2 + 3 * 2 + 2 * static_cast<float>(firstRows - 1) + 1);
    CHECK(combo.Value()->GetDesiredSize().x == comboBefore + 4 * 2);
    CHECK(look.paletteSectionGap == ColorPaletteSectionGap);
    app.SetRoot({});
}

// "More..." 칸은 원문뿐 아니라 보이는 글자(창 언어로 푼 레이블 글자)로도 찾는다(Docs/Design/
// Localization 9.2d절 LZ2d5a).
TEST(ToolElements_ColorPaletteGridFindsMoreByTheShownText) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    const CatalogEntry entries[] = {{CodeKeyTextId("ToolElements.ColorPalette.More"),
                                     CodeTextSourceRevision("More..."), "Zusatzfarben..."}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    SystemAllocator allocator;
    auto shaper = SharedPtr<test::ToolElementsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto grid = SharedPtr<ColorPaletteGrid>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(grid && grid.Value()->Initialize(
                        {.theme = &DefaultThemeColors(), .fontSize = PaletteTestFontSize}));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(grid.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({400, 400}, {}), 1));
    ColorPaletteGrid& g = *grid.Value();
    // 먼저 "More..." 레이블이 번역으로 풀렸는지 본다(찾기 실패와 구분).
    bool translated = false;
    for (usize i = 0; i < g.ChildCount() && !translated; ++i) {
        const auto* label = ElementCast<TextLabel>(g.ChildAt(i));
        translated = label && label->GetText() == "Zusatzfarben...";
    }

    REQUIRE(translated);
    CHECK(TypePaletteText(g, U'z').IsHandled() && g.Highlighted() == g.CellCount() - 1);
    app.Shutdown();
}

} // namespace rocks::ui
