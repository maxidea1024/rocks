#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/UiHostServices.h>

using namespace rocks;
using namespace rocks::ui;

// 여백·반경 단계 시험이다(Docs/Design/UiToolkit 42장 UWS1): 단계 불변식, 기본 단계 등록 값이 기존
// 기본 스타일과 같음, 다른 단계로 만든 집합이 따름, metric 키 표, host 해석 배열.

namespace {

// 기본의 어느 단계 값(간격·반경 모두)과도 겹치지 않는 시험 단계다 — 칸을 단계 대신 상수로
// 적거나 간격·반경 단계를 바꿔 쓰면 단언이 잡는다(간격 1.5·3·4.5·5·10·14·20, 반경
// 2.5·3.5·6·9).
StyleMetrics WideMetrics() noexcept {
    StyleMetrics metrics;
    metrics.spacing = {1.5f, 3.0f, 4.5f, 5.0f, 10.0f, 14.0f, 20.0f};
    metrics.radius = {2.5f, 3.5f, 6.0f, 9.0f};
    return metrics;
}

Vec4 Radii(float radius) noexcept {
    return {radius, radius, radius, radius};
}

} // namespace

TEST(UiCore_StyleMetricsDefaultsAndInvariant) {
    // 42.2절 기본 단계와 불변식(유한·0 이상·묶음 안에서 줄지 않음, 같은 값 허용).
    const StyleMetrics metrics = DefaultStyleMetrics();
    CHECK(metrics.IsValid());
    CHECK((metrics.spacing == StyleSpacing{1, 2, 3, 4, 8, 12, 16}));
    CHECK((metrics.radius == StyleRadius{2, 3, 4, 8}));
    for (usize step = 0; step < StyleMetricStepCount; ++step) {
        CHECK(StyleMetricStep(metrics, step) == FloatMetricKeyTable[step]->defaultValue(metrics));
    }

    CHECK(StyleMetricStep(metrics, StyleMetricStepCount) == 0.0f);

    // 42.6절 프리셋(Compact는 xxSmall = xSmall = 2로 겹친다)도 불변식을 지킨다.
    StyleMetrics compact = metrics;
    compact.spacing = {1, 2, 2, 3, 6, 8, 12};
    StyleMetrics comfortable = metrics;
    comfortable.spacing = {1, 2, 4, 6, 10, 16, 20};
    CHECK(compact.IsValid());
    CHECK(comfortable.IsValid());

    // 반경 묶음의 첫 단계는 간격 마지막 단계와 비교하지 않는다(2 < 16이어도 유효).
    StyleMetrics decreasing = metrics;
    decreasing.spacing.medium = 3.5f;
    StyleMetrics negative = metrics;
    negative.radius.small = -1.0f;
    StyleMetrics notFinite = metrics;
    notFinite.spacing.xLarge = NumericLimits<float>::Max() * 2.0f;
    StyleMetrics radiusDecreasing = metrics;
    radiusDecreasing.radius.large = 3.0f;
    CHECK(!decreasing.IsValid());
    CHECK(!negative.IsValid());
    CHECK(!notFinite.IsValid());
    CHECK(!radiusDecreasing.IsValid());

    StyleMetrics written = metrics;
    SetStyleMetricStep(written, 4, 9.0f);
    SetStyleMetricStep(written, StyleMetricStepCount, 99.0f);
    CHECK(written.spacing.medium == 9.0f);
    CHECK(written.radius == metrics.radius);
}

TEST(UiCore_MetricKeyTableIsConsistent) {
    // 표: index = 위치(헤더 static_assert와 같은 판정), 이름 중복 없음(대소문자 무시), 단계
    // 항목이 앞자리에 단계 순서로 있다.
    CHECK(MetricKeyTableConsistent<float>());
    CHECK(MetricKeyTableConsistent<Vec4>());
    const StringView stepNames[StyleMetricStepCount] = {
        "Spacing.Hairline", "Spacing.XXSmall", "Spacing.XSmall", "Spacing.Small",
        "Spacing.Medium",   "Spacing.Large",   "Spacing.XLarge", "Radius.Small",
        "Radius.Medium",    "Radius.Control",  "Radius.Large"};
    for (usize step = 0; step < StyleMetricStepCount; ++step) {
        CHECK(FloatMetricKeyTable[step]->name == stepNames[step]);
        CHECK(FloatMetricKeyTable[step]->owner == MetricOwner::CoreStyle);
    }

    for (usize i = 0; i < FloatMetricKeyCount; ++i) {
        for (usize j = i + 1; j < FloatMetricKeyCount; ++j) {
            CHECK(!SameStyleName(FloatMetricKeyTable[i]->name, FloatMetricKeyTable[j]->name));
        }

        for (usize j = 0; j < MarginMetricKeyCount; ++j) {
            CHECK(!SameStyleName(FloatMetricKeyTable[i]->name, MarginMetricKeyTable[j]->name));
        }
    }

    for (usize i = 0; i < MarginMetricKeyCount; ++i) {
        for (usize j = i + 1; j < MarginMetricKeyCount; ++j) {
            CHECK(!SameStyleName(MarginMetricKeyTable[i]->name, MarginMetricKeyTable[j]->name));
        }
    }
}

TEST(UiCore_DefaultMetricsRegisterTheDefaultStyles) {
    // 기본 단계 집합의 struct는 Default*Style()과 같고, 단계 항목·CoreStyle 몫 키가 들어간다.
    // EditorStyle 몫 키는 EditorStyle에만, 단계 항목은 CoreStyle에만 있다(합집합 = 표, 겹침 없음).
    SystemAllocator allocator;
    StyleSet core(allocator);
    StyleSet editor(allocator);
    REQUIRE(AddCoreStyles(core));
    REQUIRE(AddEditorStyles(editor));
    CHECK(*core.Find<ButtonStyle>("Button") == DefaultButtonStyle());
    CHECK(*core.Find<ButtonStyle>("SimpleButton") == SimpleButtonStyle());
    // 툴바는 CoreStyle, 동작 버튼 일곱 항목은 EditorStyle이다(42.7절 UWS3c3a — UE 값 그대로).
    CHECK(*core.Find<ToolBarStyle>(ToolBarStyleName) == DefaultToolBarStyle());
    CHECK(*core.Find<ToolBarStyle>(SlimToolBarStyleName) == DefaultSlimToolBarStyle());
    CHECK(DefaultToolBarStyle().buttonPadding == Vec4(2, 0, 2, 0));
    CHECK(DefaultToolBarStyle().indentedBlockPadding == Vec4(18, 2, 4, 4));
    CHECK(DefaultToolBarStyle().button.pressedPadding == Vec4(2, 3, 2, 1));
    CHECK(DefaultSlimToolBarStyle().backgroundPadding == Vec4(4, 6, 4, 6));
    CHECK(*core.Find<ToolBarStyle>(StatusBarToolBarStyleName) == DefaultStatusBarToolBarStyle());
    CHECK(DefaultStatusBarToolBarStyle().backgroundPadding == Vec4(4, 4, 4, 4));
    CHECK(DefaultStatusBarToolBarStyle().background == StyleBrush::None());
    CHECK(DefaultStatusBarToolBarStyle().iconSize == 16.0f);
    CHECK(DefaultSlimToolBarStyle().separatorPadding == Vec4(4, -5, 4, -5));
    CHECK(DefaultSlimToolBarStyle().button.pressedPadding == Vec4(8, 5, 8, 3));
    CHECK(DefaultSlimToolBarStyle().comboButton.downArrowPadding == Vec4(1, 0, 2, 0));
    struct ActionEntry {
        ActionButtonKind kind;
        bool combo;
    };
    constexpr ActionEntry actions[] = {
        {ActionButtonKind::Default, false},       {ActionButtonKind::Primary, false},
        {ActionButtonKind::Positive, false},      {ActionButtonKind::NegativeWarning, false},
        {ActionButtonKind::NegativeError, false}, {ActionButtonKind::Simple, false},
        {ActionButtonKind::Simple, true}};
    for (const ActionEntry& action : actions) {
        const StringView key = ActionButtonStyleKey(action.kind, action.combo);
        REQUIRE(editor.Find<ActionButtonStyle>(key));
        CHECK(*editor.Find<ActionButtonStyle>(key) ==
              DefaultActionButtonStyle(action.kind, action.combo));
        CHECK(!core.Find<ActionButtonStyle>(key));
    }

    CHECK(ActionButtonStyleKey(ActionButtonKind::Simple, true) == "SimpleComboButton");
    CHECK(ActionButtonStyleKey(ActionButtonKind::NegativeError) == "NegativeActionButton.Error");
    CHECK(DefaultActionButtonStyle(ActionButtonKind::Simple, true).button ==
          DefaultSimpleComboButtonStyle().button);
    CHECK(*DefaultActionButtonStyle(ActionButtonKind::Simple).textlessButton ==
          SimpleButtonStyle());
    CHECK(!DefaultActionButtonStyle(ActionButtonKind::Primary).textlessButton);
    // 이름이 같아도 형식이 다르면 다른 항목이다.
    CHECK(!editor.Find<ButtonStyle>(SimpleButtonStyleName));
    CHECK(!core.Find<ActionButtonStyle>(SimpleButtonStyleName));
    CHECK(*core.Find<ButtonStyle>(SimpleLabelButtonStyleName) == SimpleLabelButtonStyle());
    CHECK(*core.Find<ComboButtonStyle>(SimpleComboButtonStyleName) ==
          DefaultSimpleComboButtonStyle());
    CHECK(*core.Find<CheckBoxStyle>("ToggleButtonCheckbox") == DefaultToggleButtonCheckBoxStyle());
    CHECK(*core.Find<CheckBoxStyle>("TransparentCheckBox") == DefaultTransparentCheckBoxStyle());
    CHECK(*core.Find<HeaderRowStyle>("TableView.Header") == DefaultHeaderRowStyle());
    CHECK(*core.Find<DockTabStyle>("Docking.Tab") == DefaultDockTabStyle());
    CHECK(*core.Find<DockTabStyle>("Docking.MajorTab") == DefaultMajorDockTabStyle());
    CHECK(*core.Find<ComboBoxStyle>("ComboBox") == DefaultComboBoxStyle());
    CHECK(*core.Find<SpinBoxStyle>("NumericEntrySpinBox_Dark") ==
          DefaultDarkNumericEntrySpinBoxStyle());
    CHECK(*core.Find<ColorPickerStyle>(ColorPickerStyleName) == DefaultColorPickerStyle());
    // 선택기 배치 여백은 UE 값 그대로다(42.7절 UWS4a).
    CHECK(DefaultColorPickerStyle().padding == 16.0f && DefaultColorPickerStyle().rowGap == 16.0f);
    CHECK(DefaultColorPickerStyle().columnGap == 20.0f &&
          DefaultColorPickerStyle().toolButtonGap == 10.0f);
    CHECK(DefaultColorPickerStyle().previewGap == 2.0f &&
          DefaultColorPickerStyle().itemGap == 8.0f);
    CHECK(DefaultColorPickerStyle().sliderGap == 8.0f &&
          DefaultColorPickerStyle().inlineGap == 8.0f);
    CHECK(DefaultColorPickerStyle().themePadding == 8.0f &&
          DefaultColorPickerStyle().sliderLabelGap == 8.0f);
    CHECK(DefaultColorPickerStyle().previewRadius == 4.0f &&
          DefaultColorPickerStyle().sliderBarRadius == 4.0f);
    CHECK(DefaultColorPickerStyle().palettePadding == 8.0f &&
          DefaultColorPickerStyle().paletteSwatchGap == 4.0f);
    CHECK(DefaultColorPickerStyle().paletteHeaderGap == 4.0f &&
          DefaultColorPickerStyle().paletteSectionGap == 6.0f);
    CHECK(DefaultColorPickerStyle().paletteComboGap == 6.0f &&
          DefaultColorPickerStyle().paletteSwatchRadius == 2.0f);
    CHECK(DefaultColorPickerStyle().themeSwatchGap == 2.0f &&
          DefaultColorPickerStyle().themeSwatchRadius == 4.0f);
    CHECK(DefaultColorPickerStyle().themeAddButtonPadding == 4.0f &&
          DefaultColorPickerStyle().themeComboPadding == Vec4(6, 4, 4, 4));
    CHECK(DefaultColorPickerStyle().themeToolTipPadding == 2.0f &&
          DefaultColorPickerStyle().themeToolTipLinePadding == 3.0f);
    CHECK(DefaultColorPickerStyle().pickerButtonPadding == 2.0f &&
          DefaultColorPickerStyle().pickerButtonRadius == 4.0f);
    CHECK(DefaultColorPickerStyle().eyeDropperPadding == Vec4(2, 2.5f, 2, 2.5f));
    CHECK(*core.Find<SearchBoxStyle>(SearchBoxStyleName) == DefaultSearchBoxStyle());
    CHECK(DefaultSearchBoxStyle().imagePadding == Vec4(4, 0, 0, 0));
    CHECK(*core.Find<SegmentedControlStyle>(SegmentedControlStyleName) ==
          DefaultSegmentedControlStyle());
    CHECK(DefaultSegmentedControlStyle().control.padding == Vec4(8, 3, 8, 3));
    CHECK(DefaultSegmentedControlStyle().uniformPadding == Vec4(1, 1, 1, 1));
    CHECK(*core.Find<ExpandableAreaStyle>("ExpandableArea") == DefaultExpandableAreaStyle());
    CHECK(*core.Find<NoticeBoxStyle>("NoticeBox") == DefaultNoticeBoxStyle());
    CHECK(*core.Find<DropTargetStyle>("DropTarget") == DefaultDropTargetStyle());
    CHECK(*core.Find<OutputLogStyle>("OutputLog") == DefaultOutputLogStyle());
    CHECK(*core.Find<ChartStyle>(ChartStyleName) == DefaultChartStyle());
    CHECK(*core.Find<CodeEditorStyle>(CodeEditorStyleName) == DefaultCodeEditorStyle());
    CHECK(DefaultCodeEditorStyle().gutterGap == 8.0f && DefaultCodeEditorStyle().textGap == 4.0f &&
          DefaultCodeEditorStyle().findBarGap == 4.0f);
    CHECK(*core.Find<MarkdownStyle>("Markdown") == DefaultMarkdownStyle());
    CHECK(*core.Find<ToolTipStyle>("ToolTip") == DefaultToolTipStyle());
    CHECK(*core.Find<MenuStyle>("Menu") == DefaultMenuStyle());
    CHECK(*core.Find<MenuBarStyle>("MenuBar") == DefaultMenuBarStyle());
    CHECK(*core.Find<WindowStyle>("Window") == DefaultWindowStyle());

    // 기본 단계로 만든 값은 단계 도입 전 값(멤버 기본값·CoreStyles.h 상수)과 같다.
    CHECK(DefaultExpandableAreaStyle() == ExpandableAreaStyle{});
    CHECK(DefaultNoticeBoxStyle() == NoticeBoxStyle{});
    CHECK(DefaultDropTargetStyle() == DropTargetStyle{});
    CHECK(DefaultOutputLogStyle() == OutputLogStyle{});
    CHECK(DefaultChartStyle() == ChartStyle{});
    CHECK(DefaultMarkdownStyle() == MarkdownStyle{});
    CHECK(DefaultCheckBoxStyle().padding == CheckBoxStyle{}.padding);
    CHECK(DefaultTransparentCheckBoxStyle().padding == CheckBoxStyle{}.padding);
    CHECK(DefaultHeaderRowStyle().contentPadding == HeaderRowStyle{}.contentPadding);
    CHECK(DefaultHeaderRowStyle().sortIconGap == HeaderRowStyle{}.sortIconGap);
    CHECK(DefaultButtonStyle().pressedPadding == PressedButtonPadding);
    CHECK(SimpleButtonStyle().pressedPadding == PressedSimpleButtonPadding);
    CHECK(SimpleLabelButtonStyle().pressedPadding == PressedSimpleLabelButtonPadding);
    CHECK(PrimaryIconButtonStyle().pressedPadding == PressedIconButtonPadding);
    CHECK(DefaultMenuStyle().row.pressedPadding == MenuButtonPressedPadding);
    CHECK(DefaultMenuStyle().rowPadding == MenuRowPadding);
    CHECK(DefaultMenuStyle().keybindingPadding == MenuKeybindingPadding);
    CHECK(DefaultMenuStyle().panelPadding == MenuPanelPadding);
    CHECK(DefaultMenuBarStyle().button.normalPadding == MenuBarButtonPadding);
    CHECK(DefaultWindowStyle().borderPadding == WindowBorderPadding);
    CHECK(DefaultWindowStyle().appIconPadding == WindowAppIconPadding);
    CHECK(DefaultWindowStyle().titlePadding == WindowTitlePadding);
    CHECK(DefaultWindowStyle().largeAppIconSize == Vec2(45, 45));
    CHECK(DefaultWindowStyle().largeAppIconPadding == Vec4(5, 5, 5, 5));
    CHECK(WindowLargeIconTabInset == 57.0f);
    CHECK(DefaultEditableTextBoxStyle().padding == EditableTextBoxPadding);
    CHECK(DefaultToolTipStyle().shortcutPadding == ToolTipShortcutPadding);
    CHECK(DefaultDockTabStyle().tabPadding == Vec4(4, 3, 10, 4));
    CHECK(DefaultDockTabStyle().iconBorderPadding == 1.0f);
    CHECK(DefaultMajorDockTabStyle().tabPadding == Vec4(4, 4, 10, 4));
    CHECK(DefaultMajorDockTabStyle().maxTabSize == MajorTabMaxSize);
    CHECK(DefaultMajorDockTabStyle().foregroundForeground == ColorRef::FromTheme(ThemeSlot::White));

    const StyleMetrics defaults = DefaultStyleMetrics();
    for (usize i = 0; i < FloatMetricKeyCount; ++i) {
        const MetricKey<float>& key = *FloatMetricKeyTable[i];
        StyleSet& owner = key.owner == MetricOwner::CoreStyle ? core : editor;
        StyleSet& other = key.owner == MetricOwner::CoreStyle ? editor : core;
        REQUIRE(owner.Find<float>(key.name));
        CHECK(*owner.Find<float>(key.name) == key.defaultValue(defaults));
        CHECK(!other.Find<float>(key.name));
    }

    for (usize i = 0; i < MarginMetricKeyCount; ++i) {
        const MetricKey<Vec4>& key = *MarginMetricKeyTable[i];
        StyleSet& owner = key.owner == MetricOwner::CoreStyle ? core : editor;
        StyleSet& other = key.owner == MetricOwner::CoreStyle ? editor : core;
        REQUIRE(owner.Find<Vec4>(key.name));
        CHECK(*owner.Find<Vec4>(key.name) == key.defaultValue(defaults));
        CHECK(!other.Find<Vec4>(key.name));
    }
}

TEST(UiCore_OtherMetricsFollowInRegisteredStyles) {
    // 다른 단계로 만든 집합: 단계 칸은 따르고 단계 밖 UE 값(버튼 세로 1.5, 메뉴 오른쪽 5, 탭 오른쪽
    // 10)·모양 값(두께·도형 크기)은 그대로다.
    SystemAllocator allocator;
    const StyleMetrics wide = WideMetrics();
    StyleSet core(allocator);
    StyleSet editor(allocator);
    REQUIRE(AddCoreStyles(core, wide));
    REQUIRE(AddEditorStyles(editor, wide));

    const ButtonStyle* button = core.Find<ButtonStyle>("Button");
    REQUIRE(button);
    CHECK(button->normalPadding == Vec4(14, 5, 14, 5));
    CHECK(button->pressedPadding == Vec4(14, 6, 14, 4));
    CHECK(button->normal.cornerRadii == Radii(9));
    CHECK(button->normal.outlineWidth == 0.0f);
    CHECK(core.Find<ButtonStyle>("SimpleButton")->normalPadding == Vec4(3, 1.5f, 3, 1.5f));
    CHECK(core.Find<ButtonStyle>("SimpleButton")->pressedPadding == Vec4(3, 2.5f, 3, 0.5f));
    CHECK(core.Find<CheckBoxStyle>("Checkbox")->background.cornerRadii == Radii(3.5f));
    CHECK(core.Find<CheckBoxStyle>("Checkbox")->padding == Vec4(3, 0, 0, 0));
    CHECK(core.Find<CheckBoxStyle>("TransparentCheckBox")->padding == Vec4(3, 0, 0, 0));
    CHECK(core.Find<HeaderRowStyle>("TableView.Header")->contentPadding == 5.0f);
    CHECK(core.Find<HeaderRowStyle>("TableView.Header")->sortIconGap == 5.0f);
    CHECK(core.Find<CheckBoxStyle>("ToggleButtonCheckbox")->padding == Vec4(20, 3, 20, 3));
    CHECK(core.Find<CheckBoxStyle>("RadioButton")->padding == Radii(5));
    CHECK(core.Find<CheckBoxStyle>("RadioButton")->boxSize == RadioButtonBoxSize);

    const DockTabStyle* tab = core.Find<DockTabStyle>("Docking.Tab");
    REQUIRE(tab);
    CHECK(tab->tabPadding == Vec4(5, 4.5f, 10, 5));
    CHECK(tab->tabGap == 3.0f);
    CHECK(tab->foreground.cornerRadii == Vec4(6, 6, 0, 0));

    const ComboBoxStyle* combo = core.Find<ComboBoxStyle>("ComboBox");
    REQUIRE(combo);
    CHECK(combo->menuRowPadding == Vec4(10, 4.5f, 10, 4.5f));
    CHECK(combo->comboButton.button.normalPadding == Vec4(10, 1.5f, 10, 1.5f));
    CHECK(combo->comboButton.button.pressedPadding == Vec4(10, 2.5f, 10, 0.5f));
    CHECK(core.Find<ComboBoxStyle>("SimpleComboBox")->menuRowPadding == Vec4(10, 3, 10, 3));

    const SpinBoxStyle* spin = core.Find<SpinBoxStyle>("SpinBox");
    REQUIRE(spin);
    CHECK(spin->background.cornerRadii == Radii(6));
    CHECK(spin->textPadding == SpinBoxTextPadding);
    CHECK(spin->insetPadding == SpinBoxInsetPadding);
    CHECK(core.Find<ColorPickerStyle>("ColorPicker")->recessedBackground.cornerRadii == Radii(9));
    CHECK(core.Find<EditableTextBoxStyle>("NormalEditableTextBox")->padding ==
          Vec4(10, 4.5f, 10, 5));
    // 검색 상자는 반경 메트릭과 상관없이 늘 알약이다.
    const EditableTextBoxStyle& search = core.Find<SearchBoxStyle>(SearchBoxStyleName)->textBox;
    CHECK(search.normal.rounding == BrushRounding::HalfHeight &&
          search.hovered.rounding == BrushRounding::HalfHeight &&
          search.focused.rounding == BrushRounding::HalfHeight &&
          search.readOnly.rounding == BrushRounding::HalfHeight);
    CHECK(core.Find<SearchBoxStyle>(SearchBoxStyleName)->imagePadding == Vec4(5, 0, 0, 0));
    const SegmentedControlStyle* segmented =
        core.Find<SegmentedControlStyle>(SegmentedControlStyleName);
    REQUIRE(segmented);
    CHECK(segmented->control.padding == Vec4(10, 4.5f, 10, 4.5f));
    CHECK(segmented->first.padding == segmented->control.padding &&
          segmented->last.padding == segmented->control.padding);
    CHECK(segmented->uniformPadding == Radii(1.5f));
    CHECK(segmented->background.cornerRadii == Radii(6));
    CHECK(segmented->control.checkedImage.cornerRadii == Radii(6));
    CHECK(core.Find<ExpandableAreaStyle>("ExpandableArea")->headerPadding == Vec4(5, 3, 5, 3));
    CHECK(core.Find<ExpandableAreaStyle>("ExpandableArea")->arrowGap == 4.5f);
    CHECK(core.Find<ExpandableAreaStyle>("ExpandableArea")->bodyPadding ==
          ExpandableAreaBodyPadding);
    CHECK(core.Find<NoticeBoxStyle>("NoticeBox")->padding == 20.0f);
    CHECK(core.Find<DropTargetStyle>("DropTarget")->active.cornerRadii == Radii(6));
    CHECK(core.Find<OutputLogStyle>("OutputLog")->background.cornerRadii == Radii(6));
    const OutputLogStyle* log = core.Find<OutputLogStyle>("OutputLog");
    REQUIRE(log);
    CHECK(log->outerPadding == 4.5f && log->barGap == 5.0f &&
          log->listPadding == Vec4(8, 3, 0, 4) && log->filterLabelGap == 3.0f);
    const ChartStyle* chart = core.Find<ChartStyle>(ChartStyleName);
    REQUIRE(chart);
    CHECK(chart->plotMargin == ChartPlotMargin && chart->legendSpacing == ChartLegendSpacing);
    CHECK(chart->axisLabelGap == 5.0f && chart->legendSwatchGap == 5.0f);
    CHECK(chart->readoutPadding == Vec4(ChartReadoutPaddingX, 5, ChartReadoutPaddingX, 5));
    CHECK(chart->readoutGap == 10.0f && chart->flameTextIndent == 3.0f);
    const CodeEditorStyle* code = core.Find<CodeEditorStyle>(CodeEditorStyleName);
    REQUIRE(code);
    CHECK(code->gutterGap == 10.0f && code->textGap == 5.0f && code->findBarGap == 5.0f);
    CodeEditorStyle badCode = *code;
    badCode.currentLineOpacity = 2.0f;
    CHECK(core.Set<CodeEditorStyle>(CodeEditorStyleName, badCode).Error() ==
          ErrorCode::InvalidArgument);
    badCode = *code;
    badCode.findBarGap = -1.0f;
    CHECK(core.Set<CodeEditorStyle>(CodeEditorStyleName, badCode).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(core.Find<CodeEditorStyle>(CodeEditorStyleName)->currentLineOpacity ==
          DefaultCodeEditorStyle().currentLineOpacity);
    CHECK(core.Find<MarkdownStyle>("Markdown")->blockSpacing == 10.0f);
    CHECK(core.Find<MarkdownStyle>("Markdown")->cellPadding == Vec4(6, 5, 6, 5));

    const ToolTipStyle* tip = core.Find<ToolTipStyle>("ToolTip");
    REQUIRE(tip);
    CHECK(tip->padding == Radii(10));
    CHECK(tip->shortcutPadding == Vec4(5, 3, 5, 3));
    CHECK(tip->shortcutGap == ToolTipShortcutGap);

    const MenuStyle* menu = core.Find<MenuStyle>("Menu");
    REQUIRE(menu);
    CHECK(menu->panelPadding == Radii(5));
    CHECK(menu->rowPadding == Vec4(14, 1.5f, MenuRowPadding.z, 1.5f));
    CHECK(menu->row.normalPadding == Vec4(0, 3, 0, 3));
    CHECK(menu->row.pressedPadding == Vec4(0, 4, 0, 2));
    CHECK(menu->keybindingPadding == Vec4(20, 0, 5, 0));
    CHECK(menu->keybindingGap == MenuKeybindingGap);
    CHECK(menu->row.hovered.cornerRadii == Radii(3.5f));
    CHECK(core.Find<MenuBarStyle>("MenuBar")->button.normalPadding == Vec4(14, 5, 14, 5));

    const WindowStyle* window = core.Find<WindowStyle>("Window");
    REQUIRE(window);
    CHECK(window->appIconPadding == Vec4(10, 5, 10, 5));
    CHECK(window->borderPadding == Radii(4.5f));
    CHECK(window->border.cornerRadii == Radii(2.5f));
    CHECK(window->outline.cornerRadii == Radii(2.5f));
    CHECK(window->titlePadding == Vec4(5, 3, 5, 3));
    CHECK(window->outlineInset == WindowOutlineInset);

    // 툴바·동작 버튼(42.7절 UWS3c3a): 단계 칸은 따르고 단계 밖 UE 값(들여 쓴 칸 18, Slim 바탕
    // 세로 6·구분선 세로 -5·넘침 칸)은 그대로다.
    const ToolBarStyle* bar = core.Find<ToolBarStyle>(ToolBarStyleName);
    REQUIRE(bar);
    CHECK(bar->buttonPadding == Vec4(3, 0, 3, 0));
    CHECK(bar->blockPadding == Vec4(3, 3, 5, 5));
    CHECK(bar->indentedBlockPadding == Vec4(ToolBarIndentedBlockLeft, 3, 5, 5));
    CHECK(bar->separatorPadding == Vec4(1.5f, 0, 1.5f, 0));
    CHECK(bar->button.normalPadding == Vec4(3, 3, 3, 3));
    CHECK(bar->button.pressedPadding == Vec4(3, 4, 3, 2));
    CHECK(bar->toggleButton.uncheckedHoveredImage.cornerRadii == Radii(6));
    const ToolBarStyle* slim = core.Find<ToolBarStyle>(SlimToolBarStyleName);
    REQUIRE(slim);
    CHECK(slim->backgroundPadding == Vec4(5, SlimToolBarBackgroundPaddingY, 5, 6));
    CHECK(slim->checkBoxPadding == Vec4(10, 0, 10, 0));
    CHECK(slim->separatorPadding == Vec4(5, SlimToolBarSeparatorPaddingY, 5, -5));
    CHECK(slim->button.normalPadding == Vec4(10, 5, 10, 5));
    CHECK(slim->button.pressedPadding == Vec4(10, 6, 10, 4));
    CHECK(slim->comboButton.downArrowPadding == Vec4(1.5f, 0, 3, 0));
    CHECK(slim->wrapButton.padding == slim->buttonPadding);
    const ActionButtonStyle* action = editor.Find<ActionButtonStyle>(ActionButtonStyleName);
    REQUIRE(action);
    CHECK(action->contentPadding == Vec4(3, 1.5f, 3, 1.5f));
    CHECK(action->button == *button);
    const ActionButtonStyle* simpleAction = editor.Find<ActionButtonStyle>(SimpleButtonStyleName);
    REQUIRE(simpleAction && simpleAction->textlessButton);
    CHECK(*simpleAction->textlessButton == *core.Find<ButtonStyle>(SimpleButtonStyleName));

    // 선택기 배치 여백(42.7절 UWS4a): 단계 칸은 따르고 단계 밖 20·10은 그대로다.
    const ColorPickerStyle* picker = core.Find<ColorPickerStyle>(ColorPickerStyleName);
    REQUIRE(picker);
    CHECK(picker->padding == 20.0f && picker->rowGap == 20.0f && picker->previewGap == 3.0f);
    CHECK(picker->itemGap == 10.0f && picker->sliderGap == 10.0f && picker->inlineGap == 10.0f);
    CHECK(picker->themePadding == 10.0f && picker->sliderLabelGap == 10.0f);
    CHECK(picker->columnGap == ColorPickerColumnGap &&
          picker->toolButtonGap == ColorPickerToolButtonGap);
    CHECK(picker->previewRadius == 6.0f && picker->sliderBarRadius == 6.0f);
    CHECK(picker->palettePadding == 10.0f && picker->paletteSwatchGap == 5.0f);
    CHECK(picker->paletteHeaderGap == 5.0f && picker->paletteSwatchRadius == 2.5f);
    CHECK(picker->paletteSectionGap == ColorPaletteSectionGap &&
          picker->paletteComboGap == ColorPaletteComboGap);
    CHECK(picker->themeSwatchGap == 3.0f && picker->themeSwatchRadius == 6.0f);
    CHECK(picker->themeAddButtonPadding == 5.0f &&
          picker->themeComboPadding == Vec4(ColorThemeComboLeadingPadding, 5, 5, 5));
    CHECK(picker->themeToolTipPadding == 3.0f && picker->themeToolTipLinePadding == 4.5f);
    CHECK(picker->pickerButtonPadding == 3.0f && picker->pickerButtonRadius == 6.0f);
    CHECK(picker->eyeDropperPadding ==
          Vec4(3, EyeDropperVerticalPadding, 3, EyeDropperVerticalPadding));

    CHECK(*core.Find<float>("Spacing.Medium") == 10.0f);
    CHECK(*core.Find<float>("Radius.Control") == 6.0f);
    CHECK(*editor.Find<Vec4>("Menu.Label.ContentPadding") == Vec4(10, 3, 10, 3));

    // 게임 위젯 스타일은 밀도를 따르지 않는다(42.2절 범위 밖).
    auto registry = CreateStandardStyleRegistry(allocator, wide);
    REQUIRE(registry);
    const StyleSet* game = registry.Value()->FindSetRaw(GameWidgetStyleName);
    const StyleSet* registeredCore = registry.Value()->FindSetRaw(CoreStyleName);
    REQUIRE(game && registeredCore);
    CHECK(*registeredCore->Find<ButtonStyle>("Button") == *button);
    CHECK(!game->Find<float>("Spacing.Medium"));
}

TEST(UiCore_InvalidMetricsAreRejected) {
    SystemAllocator allocator;
    StyleMetrics bad = DefaultStyleMetrics();
    bad.spacing.large = 2.0f;
    StyleSet core(allocator);
    StyleSet editor(allocator);
    CHECK(AddCoreStyles(core, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(AddEditorStyles(editor, bad).Error() == ErrorCode::InvalidArgument);
    CHECK(!core.Find<ButtonStyle>("Button"));
    CHECK(editor.ParentName().IsEmpty());
    CHECK(CreateStandardStyleRegistry(allocator, bad).Error() == ErrorCode::InvalidArgument);
}

TEST(UiCore_HostResolvesMetricsPerStyleRevision) {
    SystemAllocator allocator;
    UiHostServices host(allocator);
    // 등록부가 없으면 기본 단계로 푼 기본값이다.
    CHECK(host.Metric(SpacingMediumMetric) == 8.0f);
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(10, 2, 10, 2));

    auto registry = CreateStandardStyleRegistry(allocator, WideMetrics());
    REQUIRE(registry);
    REQUIRE(host.SetStyles(registry.Value(), EditorStyleName));
    // EditorStyle 활성: EditorStyle 키는 그 집합 값, 단계 항목은 부모 CoreStyle 값이다.
    CHECK(host.Metric(SpacingMediumMetric) == 10.0f);
    CHECK(host.Metric(RadiusControlMetric) == 6.0f);
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(10, 3, 10, 3));

    // CoreStyle 활성: EditorStyle 키가 없어도 그 집합의 단계로 푼다(기본 밀도로 떨어지지 않는다).
    REQUIRE(host.SetStyles(registry.Value(), CoreStyleName));
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(10, 3, 10, 3));

    // 집합 값이 바뀌면(revision) 다시 푼다: 단계 항목을 바꾸면 기본값 식이 따르고, 키를 직접
    // 등록하면 그 값이 이긴다.
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    REQUIRE(core->Set<float>("Spacing.XXSmall", 3.5f));
    CHECK(host.Metric(SpacingXXSmallMetric) == 3.5f);
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(10, 3.5f, 10, 3.5f));
    REQUIRE(core->Set<Vec4>("Menu.Label.ContentPadding", Vec4(1, 1, 1, 1)));
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(1, 1, 1, 1));

    // 단계 항목이 불변식을 어기면 오류 로그를 남기고 기본값 식은 기본 단계로 푼다(항목 값 자체는
    // 명시 값이라 그대로 읽힌다).
    REQUIRE(core->Set<Vec4>("Menu.Label.ContentPadding", Vec4(10, 3.5f, 10, 3.5f)));
    auto broken = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    REQUIRE(broken);
    REQUIRE(broken.Value()->Set<float>("Spacing.Small", 50.0f));
    REQUIRE(registry.Value()->Register("Broken", broken.Value()));
    REQUIRE(host.SetStyles(registry.Value(), "Broken"));
    CHECK(host.Metric(SpacingSmallMetric) == 50.0f);
    CHECK(host.Metric(MenuLabelContentPaddingMetric) == Vec4(10, 2, 10, 2));
}

// 밀도 프리셋과 표준 집합 다시 만들기다(Docs/Design/UiToolkit 42.6절·42.7절 UWS5): 세 프리셋은
// 표 값이고 유효하며, 다시 만들면 CoreStyle·EditorStyle이 새 단계 값이고 GameWidgetStyle은 같은
// 집합이며 revision이 오른다. 잘못된 단계는 아무것도 바꾸지 않는다.
TEST(UiCore_DensityPresetsRebuildStandardStyles) {
    const StyleMetrics compact = DensityStyleMetrics(StyleDensity::Compact);
    const StyleMetrics comfortable = DensityStyleMetrics(StyleDensity::Comfortable);
    CHECK(DensityStyleMetrics(StyleDensity::Default) == DefaultStyleMetrics());
    CHECK(compact.IsValid() && comfortable.IsValid());
    CHECK(compact.spacing.xxSmall == 2.0f && compact.spacing.xSmall == 2.0f &&
          compact.spacing.small == 3.0f && compact.spacing.medium == 6.0f &&
          compact.spacing.large == 8.0f && compact.spacing.xLarge == 12.0f);
    CHECK(comfortable.spacing.xSmall == 4.0f && comfortable.spacing.small == 6.0f &&
          comfortable.spacing.medium == 10.0f && comfortable.spacing.large == 16.0f &&
          comfortable.spacing.xLarge == 20.0f);
    CHECK(compact.radius == DefaultStyleMetrics().radius &&
          comfortable.radius == DefaultStyleMetrics().radius);

    SystemAllocator allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleRegistry& styles = *registry.Value();
    const SharedPtr<StyleSet> game = styles.FindSet(GameWidgetStyleName);
    const SharedPtr<StyleSet> oldCore = styles.FindSet(CoreStyleName);
    REQUIRE(game && oldCore);
    const uint64 before = styles.Revision();
    REQUIRE(RebuildStandardStyles(allocator, styles, comfortable));
    CHECK(styles.Revision() > before);
    CHECK(styles.FindSet(GameWidgetStyleName).Get() == game.Get());
    CHECK(styles.FindSet(CoreStyleName).Get() != oldCore.Get());
    const ButtonStyle* button = styles.FindSet(CoreStyleName)->Find<ButtonStyle>(ButtonStyleName);
    REQUIRE(button);
    // 기본 버튼 가로 여백은 large 단계다(UE ButtonMargins 12).
    CHECK(button->normalPadding.x == comfortable.spacing.large);
    const StyleSet* editor = styles.FindSetRaw(EditorStyleName);
    REQUIRE(editor);
    CHECK(editor->ParentName() == CoreStyleName);

    // 표준 등록부가 아니면(두 이름 중 하나라도 없음) NotFound이고 아무것도 바꾸지 않는다.
    StyleRegistry partial(allocator);
    auto onlyCore = SharedPtr<StyleSet>::TryMake(allocator, allocator);
    REQUIRE(onlyCore);
    REQUIRE(partial.Register(CoreStyleName, onlyCore.Value()));
    const uint64 partialRevision = partial.Revision();
    CHECK(RebuildStandardStyles(allocator, partial, comfortable).Error() == ErrorCode::NotFound);
    CHECK(partial.FindSet(CoreStyleName).Get() == onlyCore.Value().Get());
    CHECK(!partial.FindSetRaw(EditorStyleName));
    CHECK(partial.Revision() == partialRevision);

    // 잘못된 단계(줄어듦)는 InvalidArgument이고 집합을 바꾸지 않는다.
    StyleMetrics broken = comfortable;
    broken.spacing.small = 50.0f;
    const StyleSet* kept = styles.FindSetRaw(CoreStyleName);
    const uint64 revision = styles.Revision();
    CHECK(RebuildStandardStyles(allocator, styles, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(styles.FindSetRaw(CoreStyleName) == kept && styles.Revision() == revision);
}
