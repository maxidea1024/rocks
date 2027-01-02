#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/GameWidgetStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiCore/Styles/Typeface.h>

using namespace rocks;
using namespace rocks::ui;

// 스타일 기반 시험이다(Docs/Design/UiToolkit 9.1절 UW3b). 기본 스타일 값을 14장(UE 5.8
// StarshipCoreStyle.cpp·CoreStyle.cpp)과 대조하고, 테마로 푼 brush와 이름 표를 단언한다.

namespace {

void CheckRoundedBox(const StyleBrush& brush, ThemeSlot fill, ThemeSlot outline) noexcept {
    CHECK(brush.mode == BrushMode::RoundedBox);
    CHECK(brush.fill == ColorRef::FromTheme(fill));
    CHECK(brush.outlineColor == ColorRef::FromTheme(outline));
    CHECK(brush.outlineWidth == 1.0f);
    CHECK(brush.cornerRadii == Vec4(4, 4, 4, 4));
    CHECK(brush.rounding == BrushRounding::Fixed);
}

} // namespace

TEST(UiCore_DefaultButtonStyleMatchesUe) {
    // StarshipCoreStyle.cpp 1460–1470행, CoreStyle.cpp 54–56행.
    const ButtonStyle& style = DefaultButtonStyle();
    CheckRoundedBox(style.normal, ThemeSlot::Secondary, ThemeSlot::Input);
    CheckRoundedBox(style.hovered, ThemeSlot::Hover, ThemeSlot::Input);
    CheckRoundedBox(style.pressed, ThemeSlot::Header, ThemeSlot::Input);
    CheckRoundedBox(style.disabled, ThemeSlot::Dropdown, ThemeSlot::Recessed);
    CHECK(style.normalPadding == Vec4(12, 1.5f, 12, 1.5f));
    CHECK(style.pressedPadding == Vec4(12, 2.5f, 12, 0.5f));
    CHECK(style.normalForeground == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    CHECK(style.hoveredForeground == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    CHECK(style.pressedForeground == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    CHECK(style.disabledForeground == ColorRef::FromTheme(ThemeSlot::Foreground));
}

TEST(UiCore_PrimaryAndSimpleButtonStylesMatchUe) {
    // 1445–1455행: 주 동작 버튼은 채움만 Primary 계열이고 비활성·여백·전경은 Button과 같다.
    const ButtonStyle& primary = PrimaryButtonStyle();
    CheckRoundedBox(primary.normal, ThemeSlot::Primary, ThemeSlot::Input);
    CheckRoundedBox(primary.hovered, ThemeSlot::PrimaryHover, ThemeSlot::Input);
    CheckRoundedBox(primary.pressed, ThemeSlot::PrimaryPress, ThemeSlot::Input);
    CHECK(primary.disabled == DefaultButtonStyle().disabled);
    CHECK(primary.normalPadding == DefaultButtonStyle().normalPadding);
    // 1475–1495행: 단순 버튼은 보통·비활성을 그리지 않고 올림·눌림만 외곽선 없는 Dropdown이다.
    const ButtonStyle& simple = SimpleButtonStyle();
    CHECK(simple.normal.mode == BrushMode::None && simple.disabled.mode == BrushMode::None);
    CHECK(simple.hovered.mode == BrushMode::RoundedBox);
    CHECK(simple.hovered.fill == ColorRef::FromTheme(ThemeSlot::Dropdown));
    CHECK(simple.hovered.outlineWidth == 0.0f && simple.hovered.cornerRadii == Vec4(4, 4, 4, 4));
    CHECK(simple.pressed == simple.hovered);
    CHECK(simple.normalPadding == Vec4(2, 1, 2, 1));
    CHECK(simple.pressedPadding == Vec4(2, 2, 2, 0));
    CHECK(simple.normalForeground == ColorRef::FromTheme(ThemeSlot::Foreground));
    CHECK(simple.hoveredForeground == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
}

TEST(UiCore_StyleBrushResolvesThemeColors) {
    const ThemeColors& theme = DefaultThemeColors();
    const Brush brush = DefaultButtonStyle().normal.Resolve(theme, {});
    CHECK(brush.mode == BrushMode::RoundedBox);
    CHECK(brush.tint == theme.Get(ThemeSlot::Secondary));
    CHECK(brush.outline.color == theme.Get(ThemeSlot::Input));
    CHECK(brush.outline.width == 1.0f);
    CHECK(brush.outline.cornerRadii == Vec4(4, 4, 4, 4));
    CHECK(brush.outline.rounding == BrushRounding::Fixed);
    CHECK(brush.IsValid());
    // 전경 상속 색은 문맥의 전경색을 따른다(UE FSlateColor::UseForeground).
    StyleBrush inherited = StyleBrush::Color(ThemeSlot::Panel);
    inherited.fill = ColorRef{ColorSource::Foreground};
    const StyleColorContext context{{0.25f, 0.5f, 0.75f, 1.0f}, {1, 1, 1, 1}};
    CHECK(inherited.Resolve(theme, context).tint == context.foreground);
    CHECK(StyleBrush::Color(ThemeSlot::Panel).Resolve(theme, {}).mode == BrushMode::Box);
}

// 파생 테마 색(Docs/Design/RocksStrata 44.4.1 2 — UE backplate 올림 채도 x0.5·눌림 명도 x0.5):
// 배율 1은 테마 색 그대로, 채도 0은 회색(명도 유지), 명도 0.5는 RGB 절반, 알파 그대로, 0..1로
// 자름, 유한하지 않거나 음수 배율은 InvalidArgument다.
TEST(UiCore_ColorRefThemeScaled) {
    const ThemeColors& theme = DefaultThemeColors();
    const StyleColorContext context;
    const LinearColor green = theme.Get(ThemeSlot::AccentGreen);
    auto same = ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 1.0f, 1.0f);
    REQUIRE(same);
    CHECK(same.Value().IsValid());
    CHECK(same.Value().Resolve(theme, context) == green);

    auto gray = ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 0.0f, 1.0f);
    REQUIRE(gray);
    const LinearColor grayColor = gray.Value().Resolve(theme, context);
    const float top = math::Max(green.r, math::Max(green.g, green.b));
    CHECK(math::Abs(grayColor.r - top) < 1.0e-5f);
    CHECK(math::Abs(grayColor.g - top) < 1.0e-5f);
    CHECK(math::Abs(grayColor.b - top) < 1.0e-5f);
    CHECK(grayColor.a == green.a);

    auto dark = ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 1.0f, 0.5f);
    REQUIRE(dark);
    const LinearColor darkColor = dark.Value().Resolve(theme, context);
    CHECK(math::Abs(darkColor.r - green.r * 0.5f) < 1.0e-5f);
    CHECK(math::Abs(darkColor.g - green.g * 0.5f) < 1.0e-5f);
    CHECK(math::Abs(darkColor.b - green.b * 0.5f) < 1.0e-5f);

    // 명도를 키워도 1을 넘지 않는다.
    auto bright = ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 1.0f, 100.0f);
    REQUIRE(bright);
    const LinearColor brightColor = bright.Value().Resolve(theme, context);
    CHECK(math::Max(brightColor.r, math::Max(brightColor.g, brightColor.b)) <= 1.0f + 1.0e-5f);

    CHECK(ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, -0.1f, 1.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 1.0f,
                                    platform::PlatformMath::QuietNaN<float>())
              .Error() == ErrorCode::InvalidArgument);
    // 다른 배율은 다른 색 참조다(스타일 비교가 바뀜을 본다).
    CHECK(!(dark.Value() == ColorRef::FromTheme(ThemeSlot::AccentGreen)));
}

// 편집 모드 콤보 칸 스타일(Docs/Design/RocksStrata 51.6절 — UE LevelEditorToolBar.cpp
// 1351–1460행): 바탕이 있는 보통 콤보이고 아이콘 16, 글자와의 사이 6, 좌우 10이다.
TEST(UiCore_EditorModesToolBarStyleMatchesUe) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    const ToolBarStyle* style = editor->Find<ToolBarStyle>(EditorModesToolBarStyleName);
    REQUIRE(style);
    CHECK(style->comboButton == DefaultComboButtonStyle());
    CHECK(style->comboButtonPadding == Vec4(10, 0, 10, 0));
    CHECK(style->iconSize == 16.0f);
    CHECK(style->iconPaddingWithVisibleLabel == Vec4{});
    CHECK(style->labelPadding == Vec4(6, 0, 0, 0));
}

// 플레이 묶음 backplate 칸 스타일 여섯(Docs/Design/RocksStrata 44.4.1 3 — UE StarshipStyle.cpp
// 6173–6282행): 에디터 집합에 있고, Dropdown 둥근 바탕 모서리·단추 여백·칸 여백·구분선 여백이 UE
// 값이며, Play·Stop 전경은 초록·빨강과 그 올림·눌림 파생색, RightCombo는 세로 말줄임 화살표다.
TEST(UiCore_BackplateToolBarStylesMatchUe) {
    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    struct Expected {
        StringView name;
        Vec4 corners;
        Vec4 buttonPadding;
        Vec4 slotPadding;
        Vec4 separatorPadding;
    };
    constexpr Expected expected[] = {
        {BackplateLeftToolBarStyleName, {4, 0, 0, 4}, {8, 2, 6, 2}, {10, 0, 0, 0}, {0, 0, 8, 0}},
        {BackplateLeftPlayToolBarStyleName,
         {4, 0, 0, 4},
         {8, 2, 6, 2},
         {10, 0, 0, 0},
         {0, 0, 8, 0}},
        {BackplateCenterToolBarStyleName, {0, 0, 0, 0}, {2, 2, 6, 2}, {0, 0, 0, 0}, {0, 0, 8, 0}},
        {BackplateCenterStopToolBarStyleName,
         {0, 0, 0, 0},
         {2, 2, 6, 2},
         {0, 0, 0, 0},
         {0, 0, 8, 0}},
        {BackplateRightToolBarStyleName, {0, 4, 4, 0}, {2, 2, 8, 2}, {0, 0, 4, 0}, {4, -5, 8, -5}},
        {BackplateRightComboToolBarStyleName,
         {0, 4, 4, 0},
         {7, 2, 6, 2},
         {10, 0, 0, 0},
         {8, 0, 8, 0}}};
    const ColorRef dropdown = ColorRef::FromTheme(ThemeSlot::Dropdown);
    for (const Expected& entry : expected) {
        const ToolBarStyle* style = editor->Find<ToolBarStyle>(entry.name);
        REQUIRE(style);
        CHECK(!style->showLabels);
        const ButtonStyle& button = style->button;
        for (const StyleBrush* brush :
             {&button.normal, &button.hovered, &button.pressed, &button.disabled}) {
            CHECK(brush->mode == BrushMode::RoundedBox);
            CHECK(brush->fill == dropdown);
            CHECK(brush->cornerRadii == entry.corners);
            CHECK(brush->outlineWidth == 0.0f);
        }

        CHECK(button.normalPadding == entry.buttonPadding);
        CHECK(button.pressedPadding == entry.buttonPadding);
        CHECK(style->buttonPadding == entry.slotPadding);
        CHECK(style->separatorPadding == entry.separatorPadding);
    }

    const ToolBarStyle* play = editor->Find<ToolBarStyle>(BackplateLeftPlayToolBarStyleName);
    const ToolBarStyle* stop = editor->Find<ToolBarStyle>(BackplateCenterStopToolBarStyleName);
    const ToolBarStyle* left = editor->Find<ToolBarStyle>(BackplateLeftToolBarStyleName);
    REQUIRE(play && stop && left);
    CHECK(play->button.normalForeground == ColorRef::FromTheme(ThemeSlot::AccentGreen));
    CHECK(play->button.hoveredForeground ==
          ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 0.5f, 1.0f).Value());
    CHECK(play->button.pressedForeground ==
          ColorRef::FromThemeScaled(ThemeSlot::AccentGreen, 1.0f, 0.5f).Value());
    CHECK(stop->button.normalForeground == ColorRef::FromTheme(ThemeSlot::AccentRed));
    CHECK(stop->button.hoveredForeground ==
          ColorRef::FromThemeScaled(ThemeSlot::AccentRed, 0.5f, 1.0f).Value());
    CHECK(stop->button.pressedForeground ==
          ColorRef::FromThemeScaled(ThemeSlot::AccentRed, 1.0f, 0.5f).Value());
    // 선택지 콤보(UE SettingsComboButton)는 단추에 맞닿고(왼쪽 음수 여백) 단추와 높이가 같다.
    const ToolBarStyle& slim = DefaultSlimToolBarStyle();
    const ComboButtonStyle& settings = slim.settingsComboButton;
    CHECK(settings.downArrow.vectorImage == icons::EllipsisVerticalNarrow);
    CHECK(settings.contentPadding == Vec4{});
    // 콤보는 옆 단추와 여백이 같다(44장 STD298).
    CHECK(slim.comboButton.button == slim.button);
    CHECK(slim.comboButtonPadding == slim.buttonPadding);
    CHECK(slim.settingsComboButtonPadding == Vec4(0, 0, 4, 0));
    CHECK(settings.downArrow.imageSize.y + settings.button.normalPadding.y +
              settings.button.normalPadding.w ==
          slim.iconSize + slim.button.normalPadding.y + slim.button.normalPadding.w);
    // 다른 칸은 SlimToolBar 전경 그대로다.
    CHECK(left->button.normalForeground == ColorRef::FromTheme(ThemeSlot::Foreground));

    const ToolBarStyle* combo = editor->Find<ToolBarStyle>(BackplateRightComboToolBarStyleName);
    REQUIRE(combo);
    CHECK(combo->comboButtonPadding == Vec4(1, 0, 8, 0));
    CHECK(combo->comboButton.button == combo->button);
    CHECK(combo->comboButton.downArrowPadding == Vec4(1, 0, 2, 0));
    CHECK(combo->comboButton.downArrow.vectorImage == icons::EllipsisVerticalNarrow);
    CHECK(combo->comboButton.downArrow.imageSize == Vec2(6, 24));
}

TEST(UiCore_TextStylesMatchUe) {
    // StarshipCoreStyle.cpp 34–40행·1252–1258행: 보통 Regular 10, 작게 8, 크게 14, 주 버튼 Bold 10.
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    CHECK(*styles.Find<TextStyle>("NormalText") == NormalTextStyle());
    CHECK((NormalTextStyle().font == FontStyle{Typeface::Regular, 10}));
    CHECK(NormalTextStyle().color == ColorRef{ColorSource::Foreground});
    const TextStyle* small = styles.Find<TextStyle>("SmallText");
    const TextStyle* large = styles.Find<TextStyle>("Text.Large");
    const TextStyle* primary = styles.Find<TextStyle>("PrimaryButtonText");
    REQUIRE(small && large && primary);
    CHECK((small->font == FontStyle{Typeface::Regular, 8}));
    CHECK((large->font == FontStyle{Typeface::Regular, 14}));
    CHECK((primary->font == FontStyle{Typeface::Bold, 10}));
}

TEST(UiCore_TableRowStylesMatchUnreal) {
    // StarshipCoreStyle.cpp 2174–2226행 "TableView.Row"·"SimpleTableView.Row".
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    const TableRowStyle* row = styles.Find<TableRowStyle>("TableView.Row");
    const TableRowStyle* simple = styles.Find<TableRowStyle>("SimpleTableView.Row");
    REQUIRE(row && simple);
    CHECK(*row == DefaultTableRowStyle() && *simple == DefaultSimpleTableRowStyle());
    CHECK(row->evenRow == StyleBrush::Color(ThemeSlot::Recessed) && row->oddRow == row->evenRow);
    CHECK(row->evenRowHovered == StyleBrush::Color(ThemeSlot::SelectHover) &&
          row->oddRowHovered == row->evenRowHovered);
    CHECK(row->active == StyleBrush::Color(ThemeSlot::Select) && row->activeHovered == row->active);
    CHECK(row->inactive == StyleBrush::Color(ThemeSlot::SelectInactive) &&
          row->inactiveHovered == row->inactive);
    CHECK(row->text == ColorRef::FromTheme(ThemeSlot::Foreground));
    CHECK(row->selectedText == ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    // 줄무늬는 홀수 행 바탕만 다르다(StarshipCoreStyle.cpp "TableView.AlternatingRow").
    const TableRowStyle* alternating = styles.Find<TableRowStyle>("TableView.AlternatingRow");
    REQUIRE(alternating && *alternating == DefaultAlternatingTableRowStyle());
    TableRowStyle striped = *row;
    striped.oddRow = StyleBrush::Color(ThemeSlot::Background);
    CHECK(*alternating == striped);
    CHECK(simple->evenRow == StyleBrush::None() && simple->oddRow == StyleBrush::None());
    CHECK(simple->evenRowHovered == row->evenRowHovered && simple->active == row->active);
    CHECK(simple->selectedText == ColorRef::FromTheme(ThemeSlot::ForegroundInverted));
}

TEST(UiCore_StyleSetFindsReplacesAndFallsBack) {
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    REQUIRE(styles.Find<ButtonStyle>("Button") && styles.Find<ButtonStyle>("PrimaryButton") &&
            styles.Find<ButtonStyle>("SimpleButton"));
    CHECK(*styles.Find<ButtonStyle>("PrimaryButton") == PrimaryButtonStyle());
    // 이름은 UE FName처럼 ASCII 대소문자를 가리지 않고, 없는 이름은 nullptr다(부품의 내장 기본값은
    // 부품이 쓴다).
    CHECK(styles.Find<ButtonStyle>("button") == styles.Find<ButtonStyle>("Button"));
    CHECK(styles.Find<ScrollBarStyle>("ScrollBar") == styles.Find<ScrollBarStyle>("Scrollbar"));
    CHECK(!styles.Find<ButtonStyle>("Missing"));
    CHECK(!styles.Find<TextStyle>("Missing"));
    // 같은 이름은 값을 바꾸고, 빈 이름은 거부한다.
    ButtonStyle custom = DefaultButtonStyle();
    custom.normalPadding = {1, 2, 3, 4};
    REQUIRE(styles.Set<ButtonStyle>("Button", custom));
    CHECK(styles.Find<ButtonStyle>("Button")->normalPadding == Vec4(1, 2, 3, 4));
    CHECK(!styles.Set<ButtonStyle>({}, custom));
    CHECK(!styles.Set<TextStyle>({}, NormalTextStyle()));
}

TEST(UiCore_PaintListThemeDefaultsToUeDark) {
    SystemAllocator allocator;
    PaintList list(allocator);
    CHECK(&list.Theme() == &DefaultThemeColors());
    CHECK(list.Theme() == ThemeColors{});
    ThemeColors custom;
    list.SetTheme(&custom);
    CHECK(&list.Theme() == &custom);
    // Clear는 그리기 기록만 지운다.
    list.Clear();
    CHECK(&list.Theme() == &custom);
    list.SetTheme(nullptr);
    CHECK(&list.Theme() == &DefaultThemeColors());
}

// Rocks Typeface 12개의 이름이 UE 기본 조합 글꼴의 typeface 이름(LegacySlateFontInfoCache.cpp
// 111–122행)과 같고, 게임 스타일(UMGCoreStyle.cpp DEFAULT_FONT → FCoreStyle::GetDefaultFontStyle —
// 같은 조합 글꼴)이 쓰는 이름(Regular·Mono·Bold·BoldCondensed·Light)을 모두 낸다(UI 툴킷 49.3절
// UO2c — UV8).
TEST(UiCore_TypefaceNamesMatchTheUeDefaultFont) {
    constexpr StringView UeDefaultTypefaces[] = {
        "Regular", "Italic",      "Bold",   "BoldItalic", "BoldCondensed", "BoldCondensedItalic",
        "Black",   "BlackItalic", "Medium", "Light",      "VeryLight",     "Mono"};
    constexpr StringView UmgCoreStyleTypefaces[] = {"Regular", "Mono", "Bold", "BoldCondensed",
                                                    "Light"};
    constexpr Typeface AllTypefaces[] = {Typeface::Regular,
                                         Typeface::Medium,
                                         Typeface::Light,
                                         Typeface::VeryLight,
                                         Typeface::Bold,
                                         Typeface::Black,
                                         Typeface::Italic,
                                         Typeface::BoldItalic,
                                         Typeface::BlackItalic,
                                         Typeface::BoldCondensed,
                                         Typeface::BoldCondensedItalic,
                                         Typeface::Mono};
    static_assert(sizeof(AllTypefaces) / sizeof(AllTypefaces[0]) ==
                  sizeof(UeDefaultTypefaces) / sizeof(UeDefaultTypefaces[0]));
    const auto named = [&](StringView name) noexcept {
        for (const Typeface typeface : AllTypefaces) {
            if (TypefaceName(typeface) == name) {
                return true;
            }
        }

        return false;
    };

    // 서로 다른 12개 이름이 UE 이름을 하나씩 덮는다.
    for (const StringView name : UeDefaultTypefaces) {
        CHECK(named(name));
    }

    for (const StringView name : UmgCoreStyleTypefaces) {
        CHECK(named(name));
    }
}

TEST(UiCore_GameWidgetStylesMatchUmgCoreStyle) {
    // UMGCoreStyle.cpp 42–91행 FUMGColor(원문 그대로 — ForegroundHover는 (0, 1, 1)).
    CHECK(GameSecondaryColor == LinearColor(0.495466f, 0.495466f, 0.495466f, 1));
    CHECK(GameInputOutlineColor == LinearColor(0.695111f, 0.695111f, 0.695111f, 1));
    CHECK(GameHeaderColor == LinearColor(0.384266f, 0.384266f, 0.384266f, 1));
    CHECK(GameHoverColor == LinearColor(0.724268f, 0.724268f, 0.724268f, 1));
    CHECK(GameForegroundColor == LinearColor(0.527115f, 0.527115f, 0.527115f, 1));
    CHECK(GameForegroundHoverColor == LinearColor(0, 1, 1, 1));
    // 407–427행 Button: RB(Secondary, 4, InputOutline, 1, Icon32x32)·RB(Hover, 4, Hover, 1)·
    // RB(Header, 4, Hover, 1), 비활성 없음, 여백 ButtonMargins 둘(CoreStyle.cpp 54행).
    const ButtonStyle& button = GameButtonStyle();
    const auto checkBrush = [](const StyleBrush& brush, LinearColor fill, LinearColor outline) {
        CHECK(brush.mode == BrushMode::RoundedBox);
        CHECK(brush.fill == ColorRef::Specified(fill));
        CHECK(brush.outlineColor == ColorRef::Specified(outline));
        CHECK(brush.outlineWidth == 1.0f);
        CHECK(brush.cornerRadii == Vec4(4, 4, 4, 4));
        CHECK(brush.imageSize == Vec2(32, 32));
    };
    checkBrush(button.normal, GameSecondaryColor, GameInputOutlineColor);
    checkBrush(button.hovered, GameHoverColor, GameHoverColor);
    checkBrush(button.pressed, GameHeaderColor, GameHoverColor);
    CHECK(button.disabled.mode == BrushMode::None);
    CHECK(button.normalPadding == Vec4(12, 1.5f, 12, 1.5f));
    CHECK(button.pressedPadding == Vec4(12, 1.5f, 12, 1.5f));
    CHECK(button.normalForeground == ColorRef::Specified(GameForegroundHoverColor));
    CHECK(button.hoveredForeground == ColorRef::Specified(GameForegroundHoverColor));
    CHECK(button.pressedForeground == ColorRef::Specified(GameForegroundHoverColor));
    CHECK(button.disabledForeground == ColorRef::Specified(GameForegroundColor));
    // 307–312행 NoBorder: brush 없음, 여백 (0,0,0,1)·(0,1,0,0), 전경 상속.
    const ButtonStyle& noBorder = GameNoBorderButtonStyle();
    CHECK(noBorder.normal.mode == BrushMode::None && noBorder.hovered.mode == BrushMode::None);
    CHECK(noBorder.pressed.mode == BrushMode::None && noBorder.disabled.mode == BrushMode::None);
    CHECK(noBorder.normalPadding == Vec4(0, 0, 0, 1));
    CHECK(noBorder.pressedPadding == Vec4(0, 1, 0, 0));
    CHECK(noBorder.normalForeground == ColorRef{ColorSource::Foreground});
    // 238–243·266–267행 글자: Regular 10·8, 색 상속.
    CHECK((GameNormalTextStyle().font == FontStyle{Typeface::Regular, 10}));
    CHECK((GameSmallTextStyle().font == FontStyle{Typeface::Regular, 8}));
    CHECK(GameNormalTextStyle().color == ColorRef{ColorSource::Foreground});
    // 722–730행 Slider: 막대 흰색(비활성 Gray 0.5 — Color.cpp 18행), 두께 2, 손잡이 8×14.
    const SliderStyle& slider = GameSliderStyle();
    CHECK(slider.bar.mode == BrushMode::Box);
    CHECK(slider.bar.fill == ColorRef::Specified({1, 1, 1, 1}));
    CHECK(slider.barHovered == slider.bar);
    CHECK(slider.barDisabled.fill == ColorRef::Specified({0.5f, 0.5f, 0.5f, 1}));
    CHECK(slider.barThickness == 2.0f);
    CHECK(slider.thumbSize == Vec2(8, 14));
    // 손잡이 그림은 PNG라 코어 brush를 쓴다(20.11절 빈칸).
    CHECK(slider.thumb == DefaultSliderStyle().thumb);
}

TEST(UiCore_GameWidgetStyleSetHasNoParentAndOnlyPortableKeys) {
    SystemAllocator allocator;
    StyleSet game(allocator);
    REQUIRE(AddGameWidgetStyles(game));
    CHECK(game.ParentName().IsEmpty());
    CHECK(*game.Find<ButtonStyle>("Button") == GameButtonStyle());
    CHECK(*game.Find<ButtonStyle>("NoBorder") == GameNoBorderButtonStyle());
    CHECK(*game.Find<TextStyle>("NormalText") == GameNormalTextStyle());
    CHECK(*game.Find<TextStyle>("SmallText") == GameSmallTextStyle());
    CHECK(*game.Find<SliderStyle>("Slider") == GameSliderStyle());
    // UMG에 없는 키(PrimaryButton)와 PNG로만 정의된 키는 없다.
    CHECK(!game.Find<ButtonStyle>("PrimaryButton"));
    CHECK(!game.Find<CheckBoxStyle>("Checkbox"));
    CHECK(!game.Find<ProgressBarStyle>("ProgressBar"));
    CHECK(!game.Find<ScrollBarStyle>("Scrollbar"));
    CHECK(!game.Find<WindowStyle>("Window"));
}

TEST(UiCore_EditorStyleSetDefersEveryPortableKeyToCoreStyle) {
    // StarshipStyle.cpp 205행 부모 CoreStyle, 3394–3395행 메뉴 레이블 여백. 다른 키는 다시 정하지
    // 않는다(170–174행 SyncParentStyles는 읽기만).
    SystemAllocator allocator;
    StyleSet editor(allocator);
    REQUIRE(AddEditorStyles(editor));
    CHECK(editor.ParentName() == CoreStyleName);
    CHECK(*editor.Find<Vec4>("Menu.Label.Padding") == Vec4(0, 0, 0, 0));
    CHECK(*editor.Find<Vec4>("Menu.Label.ContentPadding") == Vec4(10, 2, 10, 2));
    CHECK(!editor.Find<ButtonStyle>("Button"));
    CHECK(!editor.Find<TextStyle>("NormalText"));
    CHECK(!editor.Find<DockTabStyle>("Docking.Tab"));
}

// 편집기의 진행 막대는 양 끝이 둥글고, 게임이 쓰는 기본은 네모다(Docs/Design/UiToolkit 9.1절).
TEST(UiCore_EditorProgressBarHasRoundEnds) {
    SystemAllocator allocator;
    StyleSet editor(allocator);
    REQUIRE(AddEditorStyles(editor));
    const ProgressBarStyle* bar = editor.Find<ProgressBarStyle>("ProgressBar");
    REQUIRE(bar);
    CHECK(*bar == RoundedProgressBarStyle());
    CHECK(bar->background == StyleBrush::Pill(ThemeSlot::Foldout));
    CHECK(bar->fill == StyleBrush::Pill(ThemeSlot::PrimaryHover));
    CHECK(bar->marquee == StyleBrush::Pill(ThemeSlot::PrimaryHover));
    CHECK(DefaultProgressBarStyle().fill == StyleBrush::Color(ThemeSlot::PrimaryHover));
}

// StarshipStyle.cpp의 FilterBar.BasicFilterButton이다(구획 단추 — Docs/Design/UiToolkit 35.24절).
TEST(UiCore_BasicFilterButtonStyleMatchesUe) {
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    const CheckBoxStyle* button = styles.Find<CheckBoxStyle>(BasicFilterButtonStyleName);
    REQUIRE(button);
    CHECK(*button == DefaultBasicFilterButtonStyle());
    CHECK(button->type == CheckBoxType::ToggleButton);
    CHECK(button->padding == Vec4(16, 4, 16, 4));
    CHECK(button->uncheckedImage.fill == ColorRef::FromTheme(ThemeSlot::Header));
    CHECK(button->uncheckedImage.cornerRadii == Vec4(4, 4, 4, 4));
    CHECK(button->uncheckedHoveredImage.fill == ColorRef::FromTheme(ThemeSlot::Hover));
    CHECK(button->checkedImage.fill == ColorRef::FromTheme(ThemeSlot::Primary));
    CHECK(button->checkedHoveredImage.fill == ColorRef::FromTheme(ThemeSlot::PrimaryHover));
}

TEST(UiCore_SegmentedComboStylesMatchUe) {
    // StarshipCoreStyle.cpp 1777–1815행. 왼쪽·오른쪽 칸은 바깥 모서리만 둥글다.
    SystemAllocator allocator;
    StyleSet styles(allocator);
    REQUIRE(AddCoreStyles(styles));
    const CheckBoxStyle* solo = styles.Find<CheckBoxStyle>(SegmentedComboSoloStyleName);
    const CheckBoxStyle* left = styles.Find<CheckBoxStyle>(SegmentedComboLeftStyleName);
    const ComboBoxStyle* right = styles.Find<ComboBoxStyle>(SegmentedComboRightStyleName);
    REQUIRE((solo && left && right));
    CHECK(*solo == DefaultSegmentedComboSoloStyle());
    CHECK(*left == DefaultSegmentedComboLeftStyle());
    CHECK(*right == DefaultSegmentedComboRightStyle());
    for (const CheckBoxStyle* toggle : {solo, left}) {
        CHECK(toggle->type == CheckBoxType::ToggleButton);
        CHECK(toggle->padding == Vec4{});
        CHECK(toggle->uncheckedImage.fill == ColorRef::FromTheme(ThemeSlot::Dropdown));
        CHECK(toggle->uncheckedHoveredImage.fill == ColorRef::FromTheme(ThemeSlot::Hover));
        CHECK(toggle->checkedImage.fill == ColorRef::FromTheme(ThemeSlot::Primary));
        CHECK(toggle->checkedHoveredImage.fill == ColorRef::FromTheme(ThemeSlot::PrimaryHover));
        CHECK(toggle->checkedPressedImage.fill == ColorRef::FromTheme(ThemeSlot::PrimaryPress));
    }

    CHECK(solo->uncheckedPressedImage.fill == ColorRef::FromTheme(ThemeSlot::Header));
    CHECK(left->uncheckedPressedImage.fill == ColorRef::FromTheme(ThemeSlot::Secondary));
    CHECK(solo->checkedImage.cornerRadii == Vec4(4, 4, 4, 4));
    CHECK(left->checkedImage.cornerRadii == Vec4(4, 0, 0, 4));
    const ComboButtonStyle& combo = right->comboButton;
    CHECK(combo.button.normal.cornerRadii == Vec4(0, 4, 4, 0));
    CHECK(combo.button.normal.fill == ColorRef::FromTheme(ThemeSlot::Secondary));
    CHECK(combo.button.hovered.fill == ColorRef::FromTheme(ThemeSlot::Hover));
    CHECK(combo.button.pressedForeground == ColorRef::FromTheme(ThemeSlot::Primary));
    CHECK(combo.button.normalPadding == Vec4{});
    CHECK(combo.downArrow.vectorImage == icons::EllipsisVerticalNarrow);
    CHECK(right->contentPadding == Vec4(7, 0, 7, 0));
    // 왼쪽 칸(아이콘 16 + 위아래 4)과 높이가 같다.
    CHECK(combo.downArrow.imageSize.y + combo.downArrowPadding.y + combo.downArrowPadding.w == 24);
}
