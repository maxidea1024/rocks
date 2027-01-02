#include <UiCore/StyleSet.h>

#include "Styles/CoreStyleBuilders.h"
#include <UiCore/StyleRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/GameWidgetStyles.h>
#include <UiCore/Styles/MetricStyles.h>

namespace rocks::ui {

StyleSet::StyleSet(Allocator& allocator) noexcept
    : allocator_(allocator), parent_(allocator), buttons_(allocator), checkBoxes_(allocator),
      comboButtons_(allocator), comboBoxes_(allocator), dockTabs_(allocator),
      editableTexts_(allocator), editableTextBoxes_(allocator), searchBoxes_(allocator),
      segmentedControls_(allocator), actionButtons_(allocator), toolBars_(allocator),
      menuBars_(allocator), menus_(allocator), progressBars_(allocator), scrollBars_(allocator),
      hyperlinks_(allocator), expandableAreas_(allocator), noticeBoxes_(allocator),
      dropTargets_(allocator), outputLogs_(allocator), sliders_(allocator), spinBoxes_(allocator),
      colorPickers_(allocator), charts_(allocator), codeEditors_(allocator), glasses_(allocator),
      headerRows_(allocator), splitters_(allocator), tableRows_(allocator), texts_(allocator),
      markdowns_(allocator), toolTips_(allocator), windows_(allocator), brushes_(allocator),
      colors_(allocator), floats_(allocator), margins_(allocator) {
}

template <typename T>
Result<void> StyleSet::Store(Array<Entry<T>>& entries, StringView name, const T& value) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ++revision_;
    for (auto& entry : entries) {
        if (SameStyleName(entry.name.View(), name)) {
            entry.value = value;
            return Result<void>::Success();
        }
    }

    String key(allocator_);
    if (auto assigned = key.TryAssign(name); !assigned) {
        return assigned;
    }

    return entries.TryPushBack(Entry<T>{Move(key), value});
}

template <typename T>
const T* StyleSet::Lookup(const Array<Entry<T>>& entries, StringView name) noexcept {
    for (const auto& entry : entries) {
        if (SameStyleName(entry.name.View(), name)) {
            return &entry.value;
        }
    }

    return nullptr;
}

Result<void> StyleSet::SetParentName(StringView name) noexcept {
    ++revision_;
    return parent_.TryAssign(name);
}

StringView StyleSet::ParentName() const noexcept {
    return parent_.View();
}

uint64 StyleSet::Revision() const noexcept {
    return revision_;
}

Result<void> StyleSet::SetValue(StringView name, const ButtonStyle& value) noexcept {
    return Store(buttons_, name, value);
}

const ButtonStyle* StyleSet::FindValue(StringView name, const ButtonStyle*) const noexcept {
    return Lookup(buttons_, name);
}

Result<void> StyleSet::SetValue(StringView name, const CheckBoxStyle& value) noexcept {
    return Store(checkBoxes_, name, value);
}

const CheckBoxStyle* StyleSet::FindValue(StringView name, const CheckBoxStyle*) const noexcept {
    return Lookup(checkBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const DockTabStyle& value) noexcept {
    return Store(dockTabs_, name, value);
}

const DockTabStyle* StyleSet::FindValue(StringView name, const DockTabStyle*) const noexcept {
    return Lookup(dockTabs_, name);
}

Result<void> StyleSet::SetValue(StringView name, const MenuBarStyle& value) noexcept {
    return Store(menuBars_, name, value);
}

const MenuBarStyle* StyleSet::FindValue(StringView name, const MenuBarStyle*) const noexcept {
    return Lookup(menuBars_, name);
}

Result<void> StyleSet::SetValue(StringView name, const MenuStyle& value) noexcept {
    if (value.glass && !IsValidGlassStyle(*value.glass)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Store(menus_, name, value);
}

const MenuStyle* StyleSet::FindValue(StringView name, const MenuStyle*) const noexcept {
    return Lookup(menus_, name);
}

Result<void> StyleSet::SetValue(StringView name, const EditableTextStyle& value) noexcept {
    return Store(editableTexts_, name, value);
}

const EditableTextStyle* StyleSet::FindValue(StringView name,
                                             const EditableTextStyle*) const noexcept {
    return Lookup(editableTexts_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ComboButtonStyle& value) noexcept {
    return Store(comboButtons_, name, value);
}

const ComboButtonStyle* StyleSet::FindValue(StringView name,
                                            const ComboButtonStyle*) const noexcept {
    return Lookup(comboButtons_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ComboBoxStyle& value) noexcept {
    return Store(comboBoxes_, name, value);
}

const ComboBoxStyle* StyleSet::FindValue(StringView name, const ComboBoxStyle*) const noexcept {
    return Lookup(comboBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const SpinBoxStyle& value) noexcept {
    return Store(spinBoxes_, name, value);
}

const SpinBoxStyle* StyleSet::FindValue(StringView name, const SpinBoxStyle*) const noexcept {
    return Lookup(spinBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ColorPickerStyle& value) noexcept {
    return Store(colorPickers_, name, value);
}

const ColorPickerStyle* StyleSet::FindValue(StringView name,
                                            const ColorPickerStyle*) const noexcept {
    return Lookup(colorPickers_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ChartStyle& value) noexcept {
    return Store(charts_, name, value);
}

const ChartStyle* StyleSet::FindValue(StringView name, const ChartStyle*) const noexcept {
    return Lookup(charts_, name);
}

Result<void> StyleSet::SetValue(StringView name, const CodeEditorStyle& value) noexcept {
    return IsValidCodeEditorStyle(value) ? Store(codeEditors_, name, value)
                                         : Result<void>::Failure(ErrorCode::InvalidArgument);
}

const CodeEditorStyle* StyleSet::FindValue(StringView name, const CodeEditorStyle*) const noexcept {
    return Lookup(codeEditors_, name);
}

Result<void> StyleSet::SetValue(StringView name, const GlassStyle& value) noexcept {
    if (!IsValidGlassStyle(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Store(glasses_, name, value);
}

const GlassStyle* StyleSet::FindValue(StringView name, const GlassStyle*) const noexcept {
    return Lookup(glasses_, name);
}

Result<void> StyleSet::SetValue(StringView name, const HeaderRowStyle& value) noexcept {
    return Store(headerRows_, name, value);
}

const HeaderRowStyle* StyleSet::FindValue(StringView name, const HeaderRowStyle*) const noexcept {
    return Lookup(headerRows_, name);
}

Result<void> StyleSet::SetValue(StringView name, const SplitterStyle& value) noexcept {
    return Store(splitters_, name, value);
}

const SplitterStyle* StyleSet::FindValue(StringView name, const SplitterStyle*) const noexcept {
    return Lookup(splitters_, name);
}

Result<void> StyleSet::SetValue(StringView name, const TableRowStyle& value) noexcept {
    return Store(tableRows_, name, value);
}

const TableRowStyle* StyleSet::FindValue(StringView name, const TableRowStyle*) const noexcept {
    return Lookup(tableRows_, name);
}

Result<void> StyleSet::SetValue(StringView name, const EditableTextBoxStyle& value) noexcept {
    return Store(editableTextBoxes_, name, value);
}

const EditableTextBoxStyle* StyleSet::FindValue(StringView name,
                                                const EditableTextBoxStyle*) const noexcept {
    return Lookup(editableTextBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const SearchBoxStyle& value) noexcept {
    return Store(searchBoxes_, name, value);
}

const SearchBoxStyle* StyleSet::FindValue(StringView name, const SearchBoxStyle*) const noexcept {
    return Lookup(searchBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const SegmentedControlStyle& value) noexcept {
    return Store(segmentedControls_, name, value);
}

const SegmentedControlStyle* StyleSet::FindValue(StringView name,
                                                 const SegmentedControlStyle*) const noexcept {
    return Lookup(segmentedControls_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ActionButtonStyle& value) noexcept {
    return Store(actionButtons_, name, value);
}

const ActionButtonStyle* StyleSet::FindValue(StringView name,
                                             const ActionButtonStyle*) const noexcept {
    return Lookup(actionButtons_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ToolBarStyle& value) noexcept {
    return Store(toolBars_, name, value);
}

const ToolBarStyle* StyleSet::FindValue(StringView name, const ToolBarStyle*) const noexcept {
    return Lookup(toolBars_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ProgressBarStyle& value) noexcept {
    return Store(progressBars_, name, value);
}

const ProgressBarStyle* StyleSet::FindValue(StringView name,
                                            const ProgressBarStyle*) const noexcept {
    return Lookup(progressBars_, name);
}

Result<void> StyleSet::SetValue(StringView name, const HyperlinkStyle& value) noexcept {
    return Store(hyperlinks_, name, value);
}

const HyperlinkStyle* StyleSet::FindValue(StringView name, const HyperlinkStyle*) const noexcept {
    return Lookup(hyperlinks_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ExpandableAreaStyle& value) noexcept {
    return Store(expandableAreas_, name, value);
}

const ExpandableAreaStyle* StyleSet::FindValue(StringView name,
                                               const ExpandableAreaStyle*) const noexcept {
    return Lookup(expandableAreas_, name);
}

Result<void> StyleSet::SetValue(StringView name, const NoticeBoxStyle& value) noexcept {
    return Store(noticeBoxes_, name, value);
}

const NoticeBoxStyle* StyleSet::FindValue(StringView name, const NoticeBoxStyle*) const noexcept {
    return Lookup(noticeBoxes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const OutputLogStyle& value) noexcept {
    return Store(outputLogs_, name, value);
}

const OutputLogStyle* StyleSet::FindValue(StringView name, const OutputLogStyle*) const noexcept {
    return Lookup(outputLogs_, name);
}

Result<void> StyleSet::SetValue(StringView name, const DropTargetStyle& value) noexcept {
    return Store(dropTargets_, name, value);
}

const DropTargetStyle* StyleSet::FindValue(StringView name, const DropTargetStyle*) const noexcept {
    return Lookup(dropTargets_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ScrollBarStyle& value) noexcept {
    return Store(scrollBars_, name, value);
}

const ScrollBarStyle* StyleSet::FindValue(StringView name, const ScrollBarStyle*) const noexcept {
    return Lookup(scrollBars_, name);
}

Result<void> StyleSet::SetValue(StringView name, const SliderStyle& value) noexcept {
    return Store(sliders_, name, value);
}

const SliderStyle* StyleSet::FindValue(StringView name, const SliderStyle*) const noexcept {
    return Lookup(sliders_, name);
}

Result<void> StyleSet::SetValue(StringView name, const TextStyle& value) noexcept {
    return Store(texts_, name, value);
}

const TextStyle* StyleSet::FindValue(StringView name, const TextStyle*) const noexcept {
    return Lookup(texts_, name);
}

Result<void> StyleSet::SetValue(StringView name, const MarkdownStyle& value) noexcept {
    return Store(markdowns_, name, value);
}

const MarkdownStyle* StyleSet::FindValue(StringView name, const MarkdownStyle*) const noexcept {
    return Lookup(markdowns_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ToolTipStyle& value) noexcept {
    return Store(toolTips_, name, value);
}

const ToolTipStyle* StyleSet::FindValue(StringView name, const ToolTipStyle*) const noexcept {
    return Lookup(toolTips_, name);
}

Result<void> StyleSet::SetValue(StringView name, const WindowStyle& value) noexcept {
    return Store(windows_, name, value);
}

const WindowStyle* StyleSet::FindValue(StringView name, const WindowStyle*) const noexcept {
    return Lookup(windows_, name);
}

Result<void> StyleSet::SetValue(StringView name, const StyleBrush& value) noexcept {
    return Store(brushes_, name, value);
}

const StyleBrush* StyleSet::FindValue(StringView name, const StyleBrush*) const noexcept {
    return Lookup(brushes_, name);
}

Result<void> StyleSet::SetValue(StringView name, const ColorRef& value) noexcept {
    return Store(colors_, name, value);
}

const ColorRef* StyleSet::FindValue(StringView name, const ColorRef*) const noexcept {
    return Lookup(colors_, name);
}

Result<void> StyleSet::SetValue(StringView name, const float& value) noexcept {
    return Store(floats_, name, value);
}

const float* StyleSet::FindValue(StringView name, const float*) const noexcept {
    return Lookup(floats_, name);
}

Result<void> StyleSet::SetValue(StringView name, const Vec4& value) noexcept {
    return Store(margins_, name, value);
}

const Vec4* StyleSet::FindValue(StringView name, const Vec4*) const noexcept {
    return Lookup(margins_, name);
}

namespace {

// owner 집합 몫의 형식 T metric 키를 metrics 기본값으로 넣는다(42.2절).
template <typename T>
Result<void> AddMetricKeys(StyleSet& styles, MetricOwner owner,
                           const StyleMetrics& metrics) noexcept {
    for (usize i = 0; i < MetricKeys<T>::Count; ++i) {
        const MetricKey<T>& key = *MetricKeys<T>::Begin()[i];
        if (key.owner != owner) {
            continue;
        }

        if (auto added = styles.Set<T>(key.name, key.defaultValue(metrics)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddOwnedMetricKeys(StyleSet& styles, MetricOwner owner,
                                const StyleMetrics& metrics) noexcept {
    Result<void> added = AddMetricKeys<float>(styles, owner, metrics);
    if (added) {
        added = AddMetricKeys<Vec4>(styles, owner, metrics);
    }

    return added;
}

} // namespace

Result<void> AddCoreStyles(StyleSet& styles, const StyleMetrics& metrics) noexcept {
    if (!metrics.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 글꼴은 StarshipCoreStyle.cpp 34–40행(Small Regular 8, NormalBold Bold 10, Large Regular 14),
    // 색은 모두 NormalText처럼 상속 전경색이다(1252–1258행).
    const TextStyle small{{Typeface::Regular, SmallFontSize}, {ColorSource::Foreground}};
    const TextStyle primaryButton{{Typeface::Bold, NormalFontSize}, {ColorSource::Foreground}};
    const TextStyle large{{Typeface::Regular, LargeFontSize}, {ColorSource::Foreground}};
    Result<void> added = styles.Set<ButtonStyle>(ButtonStyleName, detail::MakeButtonStyle(metrics));
    if (added) {
        added = styles.Set<ButtonStyle>(PrimaryButtonStyleName,
                                        detail::MakePrimaryButtonStyle(metrics));
    }

    if (added) {
        added =
            styles.Set<ButtonStyle>(SimpleButtonStyleName, detail::MakeSimpleButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<ButtonStyle>(SimpleLabelButtonStyleName,
                                        detail::MakeSimpleLabelButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<ButtonStyle>("NoBorder", NoBorderButtonStyle());
    }

    if (added) {
        added = styles.Set<TextStyle>("NormalText", NormalTextStyle());
    }

    if (added) {
        added = styles.Set<TextStyle>("SmallText", small);
    }

    if (added) {
        added = styles.Set<TextStyle>("PrimaryButtonText", primaryButton);
    }

    if (added) {
        added = styles.Set<TextStyle>("Text.Large", large);
    }

    // 그 밖의 Element 스타일 기본값이다(UE 키: Checkbox·Docking.Tab·Slider·ProgressBar·Scrollbar·
    // Window, Rocks 이름: ToolTip·Menu·MenuBar — UE에는 ToolTip.Font·ToolTip.Background 같은 낱개
    // 키만 있다).
    if (added) {
        added = styles.Set<CheckBoxStyle>(CheckBoxStyleName, detail::MakeCheckBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>(ToggleButtonCheckBoxStyleName,
                                          detail::MakeToggleButtonCheckBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>(ToggleButtonCheckBoxAltStyleName,
                                          detail::MakeToggleButtonCheckBoxAltStyle(metrics));
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>(BasicFilterButtonStyleName,
                                          detail::MakeBasicFilterButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>(TransparentCheckBoxStyleName,
                                          detail::MakeTransparentCheckBoxStyle(metrics));
    }

    if (added) {
        added =
            styles.Set<CheckBoxStyle>(RadioButtonStyleName, detail::MakeRadioButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<DockTabStyle>(DockTabStyleName, detail::MakeDockTabStyle(metrics));
    }

    if (added) {
        added =
            styles.Set<DockTabStyle>(MajorDockTabStyleName, detail::MakeMajorDockTabStyle(metrics));
    }

    if (added) {
        added = styles.Set<SliderStyle>("Slider", DefaultSliderStyle());
    }

    if (added) {
        added = styles.Set<ProgressBarStyle>("ProgressBar", DefaultProgressBarStyle());
    }

    if (added) {
        added = styles.Set<ScrollBarStyle>("Scrollbar", detail::MakeScrollBarStyle(metrics));
    }

    // 링크·펼침 영역은 UE 키, 알림 상자는 Rocks 이름이다(31.10절).
    if (added) {
        added = styles.Set<HyperlinkStyle>("Hyperlink", DefaultHyperlinkStyle());
    }

    if (added) {
        added = styles.Set<ExpandableAreaStyle>("ExpandableArea",
                                                detail::MakeExpandableAreaStyle(metrics));
    }

    if (added) {
        added = styles.Set<NoticeBoxStyle>("NoticeBox", detail::MakeNoticeBoxStyle(metrics));
    }

    // 드롭 대상 표시는 Rocks 이름이다(36.10절 — UE는 SDropTarget 인자).
    if (added) {
        added = styles.Set<DropTargetStyle>("DropTarget", detail::MakeDropTargetStyle(metrics));
    }

    // Output Log는 Rocks 이름이다(37.3절 — UE "Log.Normal" 등 여러 키를 한 형식으로).
    if (added) {
        added = styles.Set<OutputLogStyle>("OutputLog", detail::MakeOutputLogStyle(metrics));
    }

    if (added) {
        added = styles.Set<EditableTextStyle>("NormalEditableText", DefaultEditableTextStyle());
    }

    if (added) {
        added = styles.Set<EditableTextBoxStyle>("NormalEditableTextBox",
                                                 detail::MakeEditableTextBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<ComboButtonStyle>(ComboButtonStyleName,
                                             detail::MakeComboButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<ComboButtonStyle>(SimpleComboButtonStyleName,
                                             detail::MakeSimpleComboButtonStyle(metrics));
    }

    if (added) {
        added = styles.Set<ComboBoxStyle>(ComboBoxStyleName, detail::MakeComboBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<ComboBoxStyle>(SimpleComboBoxStyleName,
                                          detail::MakeSimpleComboBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<SpinBoxStyle>("SpinBox", detail::MakeSpinBoxStyle(metrics));
    }

    // UE는 숫자 입력 칸도 같은 값이다(StarshipCoreStyle 630행 — "NumericEntrySpinBox" =
    // DefaultSpinBox).
    if (added) {
        added = styles.Set<SpinBoxStyle>("NumericEntrySpinBox", detail::MakeSpinBoxStyle(metrics));
    }

    if (added) {
        added = styles.Set<SpinBoxStyle>("NumericEntrySpinBox_Dark",
                                         detail::MakeDarkNumericEntrySpinBoxStyle(metrics));
    }

    // 색 선택 부품 묶음이다(UE "ColorPicker.*" 키들 — 25.2절).
    if (added) {
        added = styles.Set<ColorPickerStyle>(ColorPickerStyleName,
                                             detail::MakeColorPickerStyle(metrics));
    }

    // 차트 여백은 Rocks 이름이다(42.7절 UWS4c).
    if (added) {
        added = styles.Set<ChartStyle>(ChartStyleName, detail::MakeChartStyle(metrics));
    }

    // 코드 편집기의 색과 여백이다(53.13.7절).
    if (added) {
        added =
            styles.Set<CodeEditorStyle>(CodeEditorStyleName, detail::MakeCodeEditorStyle(metrics));
    }

    // Liquid glass 기본값이다(Docs/Design/UiToolkit 43.6절 — 여백 단계와 무관한 광학 값).
    if (added) {
        added = styles.Set<GlassStyle>(GlassStyleName, GlassStyle{});
    }

    if (added) {
        added = styles.Set<TableRowStyle>("ComboBox.Row", detail::MakeComboBoxRowStyle(metrics));
    }

    if (added) {
        added = styles.Set<TableRowStyle>("TableView.Row", detail::MakeTableRowStyle());
    }

    if (added) {
        added = styles.Set<TableRowStyle>("TableView.AlternatingRow",
                                          detail::MakeAlternatingTableRowStyle());
    }

    if (added) {
        added = styles.Set<TableRowStyle>("SimpleTableView.Row", detail::MakeSimpleTableRowStyle());
    }

    // 경로 표시 조각 버튼(UE "BreadcrumbButton" — 26.7절).
    if (added) {
        added =
            styles.Set<ButtonStyle>("BreadcrumbButton", detail::MakeBreadcrumbButtonStyle(metrics));
    }

    // 검색 상자(UE "SearchBox" — 26.6절).
    if (added) {
        added = styles.Set<SearchBoxStyle>(SearchBoxStyleName, detail::MakeSearchBoxStyle(metrics));
    }

    // 세그먼트 컨트롤(UE "SegmentedControl" — 31.5절).
    if (added) {
        added = styles.Set<SegmentedControlStyle>(SegmentedControlStyleName,
                                                  detail::MakeSegmentedControlStyle(metrics));
    }

    // 단추와 좁은 메뉴 단추를 붙인 칸(UE "SegmentedCombo.*")이다.
    if (added) {
        added = styles.Set<CheckBoxStyle>(SegmentedComboSoloStyleName,
                                          detail::MakeSegmentedComboSoloStyle(metrics));
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>(SegmentedComboLeftStyleName,
                                          detail::MakeSegmentedComboLeftStyle(metrics));
    }

    if (added) {
        added = styles.Set<ComboBoxStyle>(SegmentedComboRightStyleName,
                                          detail::MakeSegmentedComboRightStyle(metrics));
    }

    // 툴바(UE "ToolBar"·"SlimToolBar" — StarshipCoreStyle.cpp 2362·2460행, 32.2절).
    if (added) {
        added = styles.Set<ToolBarStyle>(ToolBarStyleName, detail::MakeToolBarStyle(metrics));
    }

    if (added) {
        added =
            styles.Set<ToolBarStyle>(SlimToolBarStyleName, detail::MakeSlimToolBarStyle(metrics));
    }

    // 상태 표시줄 툴바(UE "StatusBarToolBar" — Docs/Design/RocksStrata 44.4.3 1).
    if (added) {
        added = styles.Set<ToolBarStyle>(StatusBarToolBarStyleName,
                                         detail::MakeStatusBarToolBarStyle(metrics));
    }

    // 분할 막대(UE "Splitter"·"SplitterPanel" — 26.4절).
    if (added) {
        added = styles.Set<SplitterStyle>("Splitter", DefaultSplitterStyle());
    }

    if (added) {
        added = styles.Set<SplitterStyle>("SplitterPanel", DefaultSplitterPanelStyle());
    }

    // 열 머리(UE "TableView.Header" — 26.5절).
    if (added) {
        added = styles.Set<HeaderRowStyle>("TableView.Header", detail::MakeHeaderRowStyle(metrics));
    }

    if (added) {
        added = styles.Set<ToolTipStyle>(ToolTipStyleName, detail::MakeToolTipStyle(metrics));
    }

    // 마크다운 뷰(Docs/Design/UiToolkit 28.3절 — UE에 없음, GitHub 기본 모양).
    if (added) {
        added = styles.Set<MarkdownStyle>("Markdown", detail::MakeMarkdownStyle(metrics));
    }

    if (added) {
        added = styles.Set<WindowStyle>(WindowStyleName, detail::MakeWindowStyle(metrics));
    }

    if (added) {
        added = styles.Set<MenuStyle>(MenuStyleName, detail::MakeMenuStyle(metrics));
    }

    if (added) {
        added = styles.Set<MenuBarStyle>("MenuBar", detail::MakeMenuBarStyle(metrics));
    }

    // 단계 항목과 CoreStyle 몫 metric 키다(42.2절).
    if (added) {
        added = AddOwnedMetricKeys(styles, MetricOwner::CoreStyle, metrics);
    }

    return added;
}

Result<void> AddEditorStyles(StyleSet& styles, const StyleMetrics& metrics) noexcept {
    if (!metrics.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // StarshipStyle.cpp 205행 SetParentStyleName("CoreStyle"). 메뉴 레이블 여백(3394–3395행)과
    // ToolElements 부품 키는 EditorStyle 몫 metric 키다.
    Result<void> added = styles.SetParentName(CoreStyleName);
    if (added) {
        added = AddOwnedMetricKeys(styles, MetricOwner::EditorStyle, metrics);
    }

    // 편집기의 진행 막대는 양 끝이 둥글다(9.1절 — UE 기본은 네모다). 편집기 창의 막대는 모두 이
    // 키를 따르고, 게임의 기본(CoreStyle)은 그대로 네모다.
    if (added) {
        added = styles.Set<ProgressBarStyle>("ProgressBar", RoundedProgressBarStyle());
    }

    // 동작 버튼 일곱 항목(UE FToolWidgetsStyle — 부모가 AppStyle인 별도 집합, ToolWidgetsStyle.cpp
    // 38–147행. Rocks는 ToolElements 몫인 EditorStyle에 둔다 — 42.7절 UWS3c3a).
    struct ActionEntry {
        ActionButtonKind kind;
        bool combo;
    };
    constexpr ActionEntry actions[] = {
        {ActionButtonKind::Default, false},         {ActionButtonKind::Positive, false},
        {ActionButtonKind::NegativeWarning, false}, {ActionButtonKind::NegativeError, false},
        {ActionButtonKind::Simple, true},           {ActionButtonKind::Simple, false},
        {ActionButtonKind::Primary, false}};
    for (const ActionEntry& action : actions) {
        if (!added) {
            break;
        }

        added = styles.Set<ActionButtonStyle>(
            ActionButtonStyleKey(action.kind, action.combo),
            detail::MakeActionButtonStyle(metrics, action.kind, action.combo));
    }

    // 플레이 묶음 backplate 칸 스타일 여섯(UE StarshipStyle.cpp 6173–6282행 — Docs/Design/
    // RocksStrata 44.4.1 3).
    struct BackplateEntry {
        StringView name;
        detail::BackplateToolBarKind kind;
    };
    constexpr BackplateEntry backplates[] = {
        {BackplateLeftToolBarStyleName, detail::BackplateToolBarKind::Left},
        {BackplateLeftPlayToolBarStyleName, detail::BackplateToolBarKind::LeftPlay},
        {BackplateCenterToolBarStyleName, detail::BackplateToolBarKind::Center},
        {BackplateCenterStopToolBarStyleName, detail::BackplateToolBarKind::CenterStop},
        {BackplateRightToolBarStyleName, detail::BackplateToolBarKind::Right},
        {BackplateRightComboToolBarStyleName, detail::BackplateToolBarKind::RightCombo}};
    for (const BackplateEntry& backplate : backplates) {
        if (!added) {
            break;
        }

        added = styles.Set<ToolBarStyle>(
            backplate.name, detail::MakeBackplateToolBarStyle(metrics, backplate.kind));
    }

    if (added) {
        added = styles.Set<ToolBarStyle>(EditorModesToolBarStyleName,
                                         detail::MakeEditorModesToolBarStyle(metrics));
    }

    // 뷰포트 툴바와 변형이다(UE StarshipStyle.cpp 2619–2995행 — Docs/Design/RocksStrata 44.4.7절).
    struct ViewportEntry {
        StringView name;
        detail::ViewportToolBarKind kind;
    };
    constexpr ViewportEntry viewports[] = {
        {ViewportToolBarStyleName, detail::ViewportToolBarKind::Normal},
        {ViewportToolBarRaisedStyleName, detail::ViewportToolBarKind::Raised},
        {ViewportTransformToolBarStyleName, detail::ViewportToolBarKind::TransformTools},
        {ViewportTransformToolBarRaisedStyleName,
         detail::ViewportToolBarKind::TransformToolsRaised},
        {ViewportWarningToolBarRaisedStyleName, detail::ViewportToolBarKind::WarningRaised}};
    for (const ViewportEntry& viewport : viewports) {
        if (!added) {
            break;
        }

        added = styles.Set<ToolBarStyle>(viewport.name,
                                         detail::MakeViewportToolBarStyle(metrics, viewport.kind));
    }

    return added;
}

Result<void> AddGameWidgetStyles(StyleSet& styles) noexcept {
    // UMGCoreStyle.cpp: Button 427행, NoBorder 323행, NormalText·SmallText 596·599행, Slider 731행.
    Result<void> added = styles.SetParentName({});
    if (added) {
        added = styles.Set<ButtonStyle>(ButtonStyleName, GameButtonStyle());
    }

    if (added) {
        added = styles.Set<ButtonStyle>("NoBorder", GameNoBorderButtonStyle());
    }

    if (added) {
        added = styles.Set<TextStyle>("NormalText", GameNormalTextStyle());
    }

    if (added) {
        added = styles.Set<TextStyle>("SmallText", GameSmallTextStyle());
    }

    if (added) {
        added = styles.Set<SliderStyle>("Slider", GameSliderStyle());
    }

    return added;
}

} // namespace rocks::ui
