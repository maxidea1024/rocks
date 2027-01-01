#include "CoreStyleBuilders.h"

#include <Base/InitializerList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/ToolBarStyle.h>

namespace rocks::ui {

namespace {

constexpr LinearColor TransparentColor{0.0f, 0.0f, 0.0f, 0.0f};
// backplate 모서리 반경·Play/Stop 전경 올림 채도·눌림 명도 배율이다(UE StarshipStyle.cpp
// 6179·6195–6196·6229–6230행).
constexpr float BackplateCornerRadius = 4.0f;
constexpr float BackplateHoverSaturationScale = 0.5f;
constexpr float BackplatePressedValueScale = 0.5f;
// backplate 여백이다(UE 고정값 — 밀도 단계가 아니다, StarshipStyle.cpp 6179–6280행). 단추 여백
// (왼쪽·위·오른쪽·아래)·칸 여백·구분선 여백을 칸 종류마다 둔다.
constexpr Vec4 BackplateLeftButtonPadding{8.0f, 2.0f, 6.0f, 2.0f};
constexpr Vec4 BackplateLeftSlotPadding{10.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 BackplateLeftSeparatorPadding{0.0f, 0.0f, 8.0f, 0.0f};
constexpr Vec4 BackplateCenterButtonPadding{2.0f, 2.0f, 6.0f, 2.0f};
constexpr Vec4 BackplateRightButtonPadding{2.0f, 2.0f, 8.0f, 2.0f};
constexpr Vec4 BackplateRightSlotPadding{0.0f, 0.0f, 4.0f, 0.0f};
constexpr Vec4 BackplateRightSeparatorPadding{4.0f, SlimToolBarSeparatorPaddingY, 8.0f,
                                              SlimToolBarSeparatorPaddingY};
constexpr Vec4 BackplateRightComboButtonPadding{7.0f, 2.0f, 6.0f, 2.0f};
constexpr Vec4 BackplateRightComboSeparatorPadding{8.0f, 0.0f, 8.0f, 0.0f};
// RightCombo 화살표 여백·콤보 칸 여백이다(6273·6280행).
constexpr Vec4 BackplateComboArrowPadding{1.0f, 0.0f, 2.0f, 0.0f};
constexpr Vec4 BackplateComboSlotPadding{1.0f, 0.0f, 8.0f, 0.0f};
// 편집 모드 콤보의 아이콘 크기, 아이콘과 글자 사이, 칸 좌우 여백이다(UE LevelEditorToolBar.cpp
// 1427–1459행 — 고정값).
constexpr float EditorModesIconSize = 16.0f;
constexpr Vec4 EditorModesLabelPadding{6.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 EditorModesSlotPadding{10.0f, 0.0f, 10.0f, 0.0f};

LinearColor SelectionColor() noexcept {
    return LinearColor::FromSRGB(Color::FromPackedRGBA(ToolBarSelectionRgba));
}

StyleBrush SelectionBrush(LinearColor color, float radius) noexcept {
    return StyleBrush::RoundedBox(color, radius, TransparentColor, 0.0f);
}

StyleBrush ExpandBrush() noexcept {
    return StyleBrush::Svg(icons::Menu, {ToolBarWrapIconSize, ToolBarWrapIconSize},
                           ThemeSlot::Foreground);
}

// 눌림 여백이다(위 +1·아래 -1 — ButtonPressOffset).
Vec4 Pressed(Vec4 normal) noexcept {
    return {normal.x, normal.y + ButtonPressOffset, normal.z, normal.w - ButtonPressOffset};
}

// 가로만 있는 여백이다.
Vec4 Horizontal(float value) noexcept {
    return {value, 0.0f, value, 0.0f};
}

// 앞 단추의 선택지 콤보다(UE SlimToolBarSettingsComboButton — StarshipCoreStyle.cpp 2439–2449행:
// 가로 여백 4, 내용 여백 0, 세로 말줄임, 화살표 여백 (1, 0)). 말줄임 그림이 아이콘보다 4 크므로(24
// 대 20) 세로 여백을 2로 두어 옆 단추와 높이를 맞춘다. bar의 button·comboButton·buttonPadding을
// 정한 뒤 부른다.
void SetSettingsCombo(ToolBarStyle& bar, const StyleSpacing& space) noexcept {
    ComboButtonStyle& combo = bar.settingsComboButton;
    combo = bar.comboButton;
    combo.button = bar.button;
    combo.button.normalPadding = {space.small, space.xxSmall, space.small, space.xxSmall};
    combo.button.pressedPadding = Pressed(combo.button.normalPadding);
    combo.contentPadding = {};
    combo.downArrow =
        StyleBrush::SvgForeground(icons::EllipsisVerticalNarrow, icons::EllipsisVerticalNarrowSize);
    combo.downArrowPadding = {space.hairline, 0.0f, space.hairline, 0.0f};
    bar.settingsComboButtonPadding = {0.0f, 0.0f, bar.buttonPadding.z, 0.0f};
}

} // namespace

namespace detail {

ToolBarStyle MakeToolBarStyle(const StyleMetrics& metrics) noexcept {
    // UE "ToolBar"(StarshipCoreStyle.cpp 2314–2362행). 여백 1·2·4는 단계 hairline·xxSmall·small,
    // 선택 강조 반경 4는 radius.control(UE RoundedSelection_16x 9분할 4/16).
    const StyleSpacing& space = metrics.spacing;
    const float radius = metrics.radius.control;
    ToolBarStyle bar;
    bar.background = StyleBrush::Color(ThemeSlot::Panel);
    bar.backgroundPadding = {0.0f, space.small, 0.0f, space.small};
    bar.comboButtonPadding = Horizontal(space.small);
    bar.buttonPadding = Horizontal(space.xxSmall);
    bar.checkBoxPadding = Horizontal(space.small);
    bar.separator = StyleBrush::Color(ThemeSlot::Background);
    bar.separatorPadding = Horizontal(space.hairline);
    bar.label = NormalTextStyle();
    bar.comboButton = MakeComboButtonStyle(metrics);
    bar.blockPadding = {space.xxSmall, space.xxSmall, space.small, space.small};
    bar.indentedBlockPadding = {ToolBarIndentedBlockLeft, space.xxSmall, space.small, space.small};

    // "ToolBar.ToggleButton": 해제는 바탕 없음, 올림 선택 색, 눌림·체크는 눌림 선택 색, 체크 중
    // 누름은 선택 색(UE 2333–2341행).
    CheckBoxStyle toggle;
    toggle.type = CheckBoxType::ToggleButton;
    toggle.uncheckedImage = StyleBrush::None();
    toggle.uncheckedPressedImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.uncheckedHoveredImage = SelectionBrush(SelectionColor(), radius);
    toggle.checkedImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.checkedHoveredImage = SelectionBrush(ToolBarSelectionPressedColor, radius);
    toggle.checkedPressedImage = SelectionBrush(SelectionColor(), radius);
    bar.toggleButton = toggle;

    // 버튼: 바탕 없음, 눌림 눌림 선택 색, 올림 선택 색, 여백 (2, 2, 2, 2)/(2, 3, 2, 1), 전경 상속
    // (UE 2345–2354행).
    ButtonStyle button;
    button.normal = StyleBrush::None();
    button.pressed = SelectionBrush(ToolBarSelectionPressedColor, radius);
    button.hovered = SelectionBrush(SelectionColor(), radius);
    button.disabled = StyleBrush::None();
    button.normalPadding = {space.xxSmall, space.xxSmall, space.xxSmall, space.xxSmall};
    button.pressedPadding = Pressed(button.normalPadding);
    button.normalForeground = ColorRef{ColorSource::Foreground};
    button.pressedForeground = ColorRef{ColorSource::Foreground};
    button.hoveredForeground = ColorRef{ColorSource::Foreground};
    button.disabledForeground = ColorRef{ColorSource::Foreground};
    bar.button = button;
    bar.iconSize = ToolBarIconSize;

    bar.wrapButton.includeSeparator = false;
    bar.wrapButton.expandBrush = ExpandBrush();
    return bar;
}

ToolBarStyle MakeSlimToolBarStyle(const StyleMetrics& metrics) noexcept {
    // UE "SlimToolBar"(2364–2440행). 여백 1·2·4·8은 단계 hairline·xxSmall·small·medium.
    const StyleSpacing& space = metrics.spacing;
    ToolBarStyle bar;
    bar.background = StyleBrush::Color(ThemeSlot::Panel);
    bar.backgroundPadding = {space.small, SlimToolBarBackgroundPaddingY, space.small,
                             SlimToolBarBackgroundPaddingY};
    bar.buttonPadding = Horizontal(space.small);
    bar.checkBoxPadding = Horizontal(space.medium);
    bar.separator = StyleBrush::Color(ThemeSlot::Recessed);
    bar.separatorPadding = {space.small, SlimToolBarSeparatorPaddingY, space.small,
                            SlimToolBarSeparatorPaddingY};
    bar.label = NormalTextStyle();
    bar.labelPadding = {space.small, 0.0f, 0.0f, 0.0f};

    // 콤보: SimpleComboButton + 아래 화살표 여백 (1, 0, 2, 0)(UE 2377–2378행).
    bar.comboButton = MakeSimpleComboButtonStyle(metrics);
    bar.comboButton.downArrowPadding = {space.hairline, 0.0f, space.xxSmall, 0.0f};

    // 버튼: SimpleButton + 전경 Foreground/ForegroundHover, 여백 (8, 4, 8, 4)/(8, 5, 8, 3)(UE
    // 2367–2374행).
    ButtonStyle button = MakeSimpleButtonStyle(metrics);
    button.normalForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.pressedForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.hoveredForeground = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    button.disabledForeground = ColorRef::FromTheme(ThemeSlot::Foreground);
    button.normalPadding = {space.medium, space.small, space.medium, space.small};
    button.pressedPadding = Pressed(button.normalPadding);
    bar.button = button;
    // 콤보도 옆 단추와 같은 여백이다(Docs/Design/RocksStrata 44장 STD298). UE는 단추 여백 (2, 1)·칸
    // 여백 0이라 올림 바탕이 아이콘과 화살표에 붙어 답답하다.
    bar.comboButton.button = button;
    bar.comboButtonPadding = bar.buttonPadding;
    SetSettingsCombo(bar, space);

    // 토글: ToggleButtonCheckbox + 여백 (8, 4, 8, 4)(UE 2416–2417행).
    bar.toggleButton = MakeToggleButtonCheckBoxStyle(metrics);
    bar.toggleButton.padding = {space.medium, space.small, space.medium, space.small};
    bar.iconSize = SlimToolBarIconSize;

    // 넘침 버튼도 옆 단추와 같은 모양·여백이다(콤보를 비우면 툴바 단추 스타일을 쓴다 —
    // Docs/Design/RocksStrata 44.4.5절). UE(2393–2412행)는 막대 높이를 꽉 채운 밝은 단색 상자와
    // 구분선이라 빈 묶음이 하나 더 있는 것처럼 보인다.
    bar.wrapButton.includeSeparator = false;
    bar.wrapButton.padding = bar.buttonPadding;
    bar.wrapButton.expandBrush = ExpandBrush();
    return bar;
}

ToolBarStyle MakeStatusBarToolBarStyle(const StyleMetrics& metrics) noexcept {
    ToolBarStyle bar = MakeSlimToolBarStyle(metrics);
    const float padding = metrics.spacing.small;
    bar.background = StyleBrush::None();
    bar.backgroundPadding = {padding, padding, padding, padding};
    bar.labelPadding = StatusBarToolBarLabelPadding;
    bar.iconSize = StatusBarToolBarIconSize;
    // 막대의 높이는 정해져 있다. 단추의 위아래 여백을 줄여야 글자 한 줄이 안에 들어간다.
    const float vertical = metrics.spacing.xxSmall;
    for (Vec4* side : {&bar.button.normalPadding, &bar.toggleButton.padding}) {
        side->y = vertical;
        side->w = vertical;
    }

    bar.button.pressedPadding = Pressed(bar.button.normalPadding);
    bar.comboButton.button = bar.button;
    return bar;
}

ToolBarStyle MakeBackplateToolBarStyle(const StyleMetrics& metrics,
                                       BackplateToolBarKind kind) noexcept {
    // UE "AssetEditorToolbar"(2443–2465행)를 바탕으로 칸 종류마다 단추 바탕·여백·칸 여백을 바꾼다.
    // 여백은 UE 고정값이다(밀도 단계가 아니다 — StarshipStyle.cpp 6179–6280행).
    ToolBarStyle bar = MakeSlimToolBarStyle(metrics);
    bar.showLabels = false;
    const bool left = kind == BackplateToolBarKind::Left || kind == BackplateToolBarKind::LeftPlay;
    const bool center =
        kind == BackplateToolBarKind::Center || kind == BackplateToolBarKind::CenterStop;
    // 모서리(왼쪽 위·오른쪽 위·오른쪽 아래·왼쪽 아래): Left (4, 0, 0, 4), Center 0, Right (0, 4, 4,
    // 0).
    const Vec4 corners = left     ? Vec4{BackplateCornerRadius, 0.0f, 0.0f, BackplateCornerRadius}
                         : center ? Vec4{}
                                  : Vec4{0.0f, BackplateCornerRadius, BackplateCornerRadius, 0.0f};
    StyleBrush plate = StyleBrush::RoundedBox(ThemeSlot::Dropdown, 0.0f);
    plate.cornerRadii = corners;
    ButtonStyle& button = bar.button;
    button.normal = plate;
    button.hovered = plate;
    button.pressed = plate;
    button.disabled = plate;
    switch (kind) {
    case BackplateToolBarKind::Left:
    case BackplateToolBarKind::LeftPlay:
        button.normalPadding = BackplateLeftButtonPadding;
        bar.buttonPadding = BackplateLeftSlotPadding;
        bar.separatorPadding = BackplateLeftSeparatorPadding;
        break;
    case BackplateToolBarKind::Center:
    case BackplateToolBarKind::CenterStop:
        // Center는 Left의 구분선 여백을 물려받는다(UE 6210·6220행 — 칸 여백만 0).
        button.normalPadding = BackplateCenterButtonPadding;
        bar.buttonPadding = {};
        bar.separatorPadding = BackplateLeftSeparatorPadding;
        break;
    case BackplateToolBarKind::Right:
        button.normalPadding = BackplateRightButtonPadding;
        bar.buttonPadding = BackplateRightSlotPadding;
        bar.separatorPadding = BackplateRightSeparatorPadding;
        break;
    case BackplateToolBarKind::RightCombo:
        // RightCombo는 Left를 복사하므로 칸 여백이 Left와 같다(UE 6261행).
        button.normalPadding = BackplateRightComboButtonPadding;
        bar.buttonPadding = BackplateLeftSlotPadding;
        bar.separatorPadding = BackplateRightComboSeparatorPadding;
        break;
    }

    button.pressedPadding = button.normalPadding;
    // Play 초록·Stop 빨강, 올림 채도 x0.5·눌림 명도 x0.5(UE 6194–6203·6227–6237행 — 테마를 따른다).
    if (kind == BackplateToolBarKind::LeftPlay || kind == BackplateToolBarKind::CenterStop) {
        const ThemeSlot accent =
            kind == BackplateToolBarKind::LeftPlay ? ThemeSlot::AccentGreen : ThemeSlot::AccentRed;
        button.normalForeground = ColorRef::FromTheme(accent);
        // 배율은 유효한 상수라 FromThemeScaled의 검사를 거치지 않고 필드에 바로 둔다.
        ColorRef hovered = ColorRef::FromTheme(accent);
        hovered.saturationScale = BackplateHoverSaturationScale;
        ColorRef pressed = ColorRef::FromTheme(accent);
        pressed.valueScale = BackplatePressedValueScale;
        button.hoveredForeground = hovered;
        button.pressedForeground = pressed;
    }

    // RightCombo는 UE "ComboButton"에 이 단추 바탕·세로 말줄임 화살표다(6271–6280행).
    if (kind == BackplateToolBarKind::RightCombo) {
        ComboButtonStyle combo = MakeComboButtonStyle(metrics);
        combo.downArrowPadding = BackplateComboArrowPadding;
        combo.downArrow = StyleBrush::Svg(icons::EllipsisVerticalNarrow,
                                          icons::EllipsisVerticalNarrowSize, ThemeSlot::White);
        combo.button = button;
        bar.comboButton = combo;
        bar.comboButtonPadding = BackplateComboSlotPadding;
    }

    return bar;
}

ToolBarStyle MakeEditorModesToolBarStyle(const StyleMetrics& metrics) noexcept {
    ToolBarStyle bar = MakeSlimToolBarStyle(metrics);
    bar.comboButton = MakeComboButtonStyle(metrics);
    bar.comboButtonPadding = EditorModesSlotPadding;
    bar.iconSize = EditorModesIconSize;
    bar.iconPadding = {};
    bar.iconPaddingWithVisibleLabel = Vec4{};
    bar.labelPadding = EditorModesLabelPadding;
    return bar;
}

} // namespace detail

const ToolBarStyle& DefaultToolBarStyle() noexcept {
    static const ToolBarStyle style = detail::MakeToolBarStyle(DefaultStyleMetrics());
    return style;
}

const ToolBarStyle& DefaultSlimToolBarStyle() noexcept {
    static const ToolBarStyle style = detail::MakeSlimToolBarStyle(DefaultStyleMetrics());
    return style;
}

const ToolBarStyle& DefaultStatusBarToolBarStyle() noexcept {
    static const ToolBarStyle style = detail::MakeStatusBarToolBarStyle(DefaultStyleMetrics());
    return style;
}

} // namespace rocks::ui
