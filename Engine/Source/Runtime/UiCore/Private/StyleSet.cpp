#include <UiCore/StyleSet.h>

#include <UiCore/StyleRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/GameWidgetStyles.h>

namespace rocks::ui {

StyleSet::StyleSet(Allocator& allocator) noexcept
    : allocator_(allocator), parent_(allocator), buttons_(allocator), checkBoxes_(allocator),
      comboButtons_(allocator), comboBoxes_(allocator), dockTabs_(allocator),
      editableTexts_(allocator), editableTextBoxes_(allocator), menuBars_(allocator),
      menus_(allocator), progressBars_(allocator), scrollBars_(allocator), hyperlinks_(allocator),
      expandableAreas_(allocator), noticeBoxes_(allocator), dropTargets_(allocator),
      outputLogs_(allocator), sliders_(allocator), spinBoxes_(allocator), colorPickers_(allocator),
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

Result<void> AddCoreStyles(StyleSet& styles) noexcept {
    // 글꼴은 StarshipCoreStyle.cpp 34–40행(Small Regular 8, NormalBold Bold 10, Large Regular 14),
    // 색은 모두 NormalText처럼 상속 전경색이다(1252–1258행).
    const TextStyle small{{Typeface::Regular, SmallFontSize}, {ColorSource::Foreground}};
    const TextStyle primaryButton{{Typeface::Bold, NormalFontSize}, {ColorSource::Foreground}};
    const TextStyle large{{Typeface::Regular, LargeFontSize}, {ColorSource::Foreground}};
    Result<void> added = styles.Set<ButtonStyle>("Button", DefaultButtonStyle());
    if (added) {
        added = styles.Set<ButtonStyle>("PrimaryButton", PrimaryButtonStyle());
    }

    if (added) {
        added = styles.Set<ButtonStyle>("SimpleButton", SimpleButtonStyle());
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
        added = styles.Set<CheckBoxStyle>("Checkbox", DefaultCheckBoxStyle());
    }

    if (added) {
        added =
            styles.Set<CheckBoxStyle>("ToggleButtonCheckbox", DefaultToggleButtonCheckBoxStyle());
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>("ToggleButtonCheckboxAlt",
                                          DefaultToggleButtonCheckBoxAltStyle());
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>("TransparentCheckBox", DefaultTransparentCheckBoxStyle());
    }

    if (added) {
        added = styles.Set<CheckBoxStyle>("RadioButton", DefaultRadioButtonStyle());
    }

    if (added) {
        added = styles.Set<DockTabStyle>("Docking.Tab", DefaultDockTabStyle());
    }

    if (added) {
        added = styles.Set<SliderStyle>("Slider", DefaultSliderStyle());
    }

    if (added) {
        added = styles.Set<ProgressBarStyle>("ProgressBar", DefaultProgressBarStyle());
    }

    if (added) {
        added = styles.Set<ScrollBarStyle>("Scrollbar", DefaultScrollBarStyle());
    }

    // 링크·펼침 영역은 UE 키, 알림 상자는 Rocks 이름이다(31.10절).
    if (added) {
        added = styles.Set<HyperlinkStyle>("Hyperlink", DefaultHyperlinkStyle());
    }

    if (added) {
        added = styles.Set<ExpandableAreaStyle>("ExpandableArea", DefaultExpandableAreaStyle());
    }

    if (added) {
        added = styles.Set<NoticeBoxStyle>("NoticeBox", DefaultNoticeBoxStyle());
    }

    // 드롭 대상 표시는 Rocks 이름이다(36.10절 — UE는 SDropTarget 인자).
    if (added) {
        added = styles.Set<DropTargetStyle>("DropTarget", DefaultDropTargetStyle());
    }

    // Output Log는 Rocks 이름이다(37.3절 — UE "Log.Normal" 등 여러 키를 한 형식으로).
    if (added) {
        added = styles.Set<OutputLogStyle>("OutputLog", DefaultOutputLogStyle());
    }

    if (added) {
        added = styles.Set<EditableTextStyle>("NormalEditableText", DefaultEditableTextStyle());
    }

    if (added) {
        added = styles.Set<EditableTextBoxStyle>("NormalEditableTextBox",
                                                 DefaultEditableTextBoxStyle());
    }

    if (added) {
        added = styles.Set<ComboButtonStyle>("ComboButton", DefaultComboButtonStyle());
    }

    if (added) {
        added = styles.Set<ComboButtonStyle>("SimpleComboButton", DefaultSimpleComboButtonStyle());
    }

    if (added) {
        added = styles.Set<ComboBoxStyle>("ComboBox", DefaultComboBoxStyle());
    }

    if (added) {
        added = styles.Set<ComboBoxStyle>("SimpleComboBox", DefaultSimpleComboBoxStyle());
    }

    if (added) {
        added = styles.Set<SpinBoxStyle>("SpinBox", DefaultSpinBoxStyle());
    }

    // UE는 숫자 입력 칸도 같은 값이다(StarshipCoreStyle 630행 — "NumericEntrySpinBox" =
    // DefaultSpinBox).
    if (added) {
        added = styles.Set<SpinBoxStyle>("NumericEntrySpinBox", DefaultSpinBoxStyle());
    }

    if (added) {
        added = styles.Set<SpinBoxStyle>("NumericEntrySpinBox_Dark",
                                         DefaultDarkNumericEntrySpinBoxStyle());
    }

    // 색 선택 부품 묶음이다(UE "ColorPicker.*" 키들 — 25.2절).
    if (added) {
        added = styles.Set<ColorPickerStyle>("ColorPicker", DefaultColorPickerStyle());
    }

    if (added) {
        added = styles.Set<TableRowStyle>("ComboBox.Row", DefaultComboBoxRowStyle());
    }

    // 경로 표시 조각 버튼(UE "BreadcrumbButton" — 26.7절).
    if (added) {
        added = styles.Set<ButtonStyle>("BreadcrumbButton", DefaultBreadcrumbButtonStyle());
    }

    // 검색 상자(UE "SearchBox" — 26.6절).
    if (added) {
        added = styles.Set<EditableTextBoxStyle>("SearchBox", DefaultSearchBoxStyle());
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
        added = styles.Set<HeaderRowStyle>("TableView.Header", DefaultHeaderRowStyle());
    }

    if (added) {
        added = styles.Set<ToolTipStyle>("ToolTip", DefaultToolTipStyle());
    }

    // 마크다운 뷰(Docs/Design/UiToolkit 28.3절 — UE에 없음, GitHub 기본 모양).
    if (added) {
        added = styles.Set<MarkdownStyle>("Markdown", DefaultMarkdownStyle());
    }

    if (added) {
        added = styles.Set<WindowStyle>("Window", DefaultWindowStyle());
    }

    if (added) {
        added = styles.Set<MenuStyle>("Menu", DefaultMenuStyle());
    }

    if (added) {
        added = styles.Set<MenuBarStyle>("MenuBar", DefaultMenuBarStyle());
    }

    return added;
}

Result<void> AddEditorStyles(StyleSet& styles) noexcept {
    // StarshipStyle.cpp 205행 SetParentStyleName("CoreStyle"), 3394–3395행 메뉴 레이블 여백.
    constexpr Vec4 MenuLabelPadding{0.0f, 0.0f, 0.0f, 0.0f};
    constexpr Vec4 MenuLabelContentPadding{10.0f, 2.0f, 10.0f, 2.0f};
    Result<void> added = styles.SetParentName(CoreStyleName);
    if (added) {
        added = styles.Set<Vec4>("Menu.Label.Padding", MenuLabelPadding);
    }

    if (added) {
        added = styles.Set<Vec4>("Menu.Label.ContentPadding", MenuLabelContentPadding);
    }

    return added;
}

Result<void> AddGameWidgetStyles(StyleSet& styles) noexcept {
    // UMGCoreStyle.cpp: Button 427행, NoBorder 323행, NormalText·SmallText 596·599행, Slider 731행.
    Result<void> added = styles.SetParentName({});
    if (added) {
        added = styles.Set<ButtonStyle>("Button", GameButtonStyle());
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
