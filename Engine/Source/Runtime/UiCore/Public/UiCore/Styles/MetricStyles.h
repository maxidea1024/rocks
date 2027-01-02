#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Text/StringView.h>
#include <UiCore/Styles/StyleMetrics.h>

namespace rocks::ui {

// metric 키를 등록하는 스타일 집합이다(Docs/Design/UiToolkit 42.2절 — UiFramework 부품 키는
// CoreStyle, ToolElements 부품 키는 EditorStyle).
enum class MetricOwner : uint8 {
    CoreStyle,
    EditorStyle,
};

// 이름 있는 여백·크기 항목의 키다(42.2절). 부품 struct가 없는 조합 부품이 쓴다. T는 float 또는
// Vec4다. 키는 이 헤더의 inline constexpr 상수로만 정의한다(오타는 컴파일 오류).
// - name: 스타일 집합 이름(`부품.부분.뜻`). 앱이 같은 이름으로 다시 등록하면 그 값이 이긴다.
// - index: 형식별 표(MetricKeys<T>()) 안 순번 — 표 위치와 같다(시험이 본다).
// - owner: 기본값을 등록하는 집합이다.
// - defaultValue: 단계로 기본값을 만드는 식이다. 활성 집합에 이름이 없으면 그 집합의 단계
//   항목으로 만든 StyleMetrics로 푼다(UiHostServices::Metric).
//
// 사용 예(부품 ApplyStyles):
//   const Vec4 gap = host.Metric(MenuLabelContentPaddingMetric);
template <typename T>
struct MetricKey {
    StringView name;
    usize index = 0;
    MetricOwner owner = MetricOwner::CoreStyle;
    T (*defaultValue)(const StyleMetrics&) noexcept = nullptr;
};

// 단계 항목이다(42.2절 — CoreStyle에 float으로 등록). 순번은 StyleMetricStep 순번과 같다.
// 부품은 단계를 직접 읽지 않고 자기 struct 필드·키를 읽는다(앱이 부품 하나만 바꿀 수 있게). 단계
// 항목은 앱 코드(갤러리 견본)와 기본값 해석이 읽는다.
inline constexpr MetricKey<float> SpacingHairlineMetric{
    "Spacing.Hairline", 0, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.hairline; }};
inline constexpr MetricKey<float> SpacingXXSmallMetric{
    "Spacing.XXSmall", 1, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> SpacingXSmallMetric{
    "Spacing.XSmall", 2, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xSmall; }};
inline constexpr MetricKey<float> SpacingSmallMetric{
    "Spacing.Small", 3, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> SpacingMediumMetric{
    "Spacing.Medium", 4, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.medium; }};
inline constexpr MetricKey<float> SpacingLargeMetric{
    "Spacing.Large", 5, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.large; }};
inline constexpr MetricKey<float> SpacingXLargeMetric{
    "Spacing.XLarge", 6, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xLarge; }};
inline constexpr MetricKey<float> RadiusSmallMetric{
    "Radius.Small", 7, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.small; }};
inline constexpr MetricKey<float> RadiusMediumMetric{
    "Radius.Medium", 8, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.medium; }};
inline constexpr MetricKey<float> RadiusControlMetric{
    "Radius.Control", 9, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.control; }};
inline constexpr MetricKey<float> RadiusLargeMetric{
    "Radius.Large", 10, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.large; }};

// 에디터 메뉴 레이블 여백이다(UE "Menu.Label.Padding" (0, 0, 0, 0)·"Menu.Label.ContentPadding"
// (10, 2, 10, 2) — StarshipStyle.cpp 3394–3395행). 10은 단계 밖 UE 값이다.
inline constexpr float MenuLabelContentHorizontalPadding = 10.0f;
inline constexpr MetricKey<Vec4> MenuLabelPaddingMetric{
    "Menu.Label.Padding", 0, MetricOwner::EditorStyle,
    [](const StyleMetrics&) noexcept { return Vec4{0.0f, 0.0f, 0.0f, 0.0f}; }};
inline constexpr MetricKey<Vec4> MenuLabelContentPaddingMetric{
    "Menu.Label.ContentPadding", 1, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{MenuLabelContentHorizontalPadding, m.spacing.xxSmall,
                    MenuLabelContentHorizontalPadding, m.spacing.xxSmall};
    }};

// UiFramework 입력 부품 키다(42.7 UWS2a). 단계 밖 UE 값은 이름 있는 상수로 둔다.
// - 오류 글자 여백 (3, 0, 3, 0): UE SErrorText·SErrorHint·SEditableTextBox 오류 팝업이 같은 값을
//   쓴다(InlineErrorText·ErrorHint·EditableTextBox 오류 팝업 — 한 키). 반경 3은 InlineErrorText
//   바탕만이다(오류 팝업 바탕은 EditableTextBoxStyle.errorMarker).
// - 검색 상자: 결과 글자 (5, 0, 2, 0)·위/아래 단추 내용 좌우 5(UE SSearchBox 62·85·109행 — 위젯
//   코드 값). 아이콘 칸 여백은 SearchBoxStyle.imagePadding이다(UE FSearchBoxStyle::ImagePadding).
// - 숫자 칸: 바깥 레이블 여백 (3, 0, 3, 0), 활성 토글 좌우 1, 좁은 색 레이블 글자 (1, 0, 6, 0)·
//   바탕 반경 3(UE SNumericEntryBox BuildLabel), 벡터 칸 색 막대 여백 3.
// - 제안 상자: 목록 판 여백 2·행 내용 (4, 1). 편집 콤보: 아이콘 단추 내용 2·칸 여백 1.
inline constexpr float SearchResultLeadingPadding = 5.0f;
inline constexpr float SearchResultButtonPadding = 5.0f;
inline constexpr float NumericLabelTextTrailingPadding = 6.0f;
inline constexpr MetricKey<float> ErrorTextCornerRadiusMetric{
    "ErrorText.CornerRadius", 11, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.medium; }};
inline constexpr MetricKey<float> SearchBoxResultButtonPaddingMetric{
    "SearchBox.ResultButtonPadding", 12, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return SearchResultButtonPadding; }};
inline constexpr MetricKey<float> NumericEntryLabelCornerRadiusMetric{
    "NumericEntry.LabelCornerRadius", 13, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.medium; }};
inline constexpr MetricKey<float> SuggestionPopupPaddingMetric{
    "SuggestionTextBox.PopupPadding", 14, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> EditableComboButtonPaddingMetric{
    "EditableComboBox.ButtonPadding", 15, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> EditableComboSlotPaddingMetric{
    "EditableComboBox.SlotPadding", 16, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.hairline; }};
inline constexpr MetricKey<Vec4> ErrorTextPaddingMetric{
    "ErrorText.Padding", 2, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return Vec4{m.spacing.xSmall, 0, m.spacing.xSmall, 0}; }};
inline constexpr MetricKey<Vec4> SearchBoxResultTextPaddingMetric{
    "SearchBox.ResultTextPadding", 3, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{SearchResultLeadingPadding, 0, m.spacing.xxSmall, 0};
    }};
inline constexpr MetricKey<Vec4> NumericEntryLabelPaddingMetric{
    "NumericEntry.LabelPadding", 4, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return Vec4{m.spacing.xSmall, 0, m.spacing.xSmall, 0}; }};
inline constexpr MetricKey<Vec4> NumericEntryTogglePaddingMetric{
    "NumericEntry.TogglePadding", 5, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.hairline, 0, m.spacing.hairline, 0};
    }};
inline constexpr MetricKey<Vec4> NumericEntryLabelTextPaddingMetric{
    "NumericEntry.LabelTextPadding", 6, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.hairline, 0, NumericLabelTextTrailingPadding, 0};
    }};
inline constexpr MetricKey<Vec4> VectorInputLabelPaddingMetric{
    "VectorInputBox.LabelPadding", 7, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xSmall, m.spacing.xSmall, m.spacing.xSmall, m.spacing.xSmall};
    }};
inline constexpr MetricKey<Vec4> SuggestionRowPaddingMetric{
    "SuggestionTextBox.RowPadding", 8, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.small, m.spacing.hairline, m.spacing.small, m.spacing.hairline};
    }};

// UWS2b 팝업·알림·표시 부품 값이다(Docs/Design/UiToolkit 42.7절 UWS2b).
// - 알림 상자(UE SNotificationItemImpl::ConstructInternals·SNotificationBackground): 바탕 여백
//   (16, 8), 반경 5, 아이콘 칸 뒤 10, 보조 줄 위 10·아래 2, 단추 줄 위 5, 단추마다 오른쪽 4.
// - 알림 목록(UE NotificationManagerConstants::NotificationOffset): 오른쪽 15, 아래·알림 사이 20.
// - 머리글(UE SHeader): 내용 좌우 5. 글자 입력 팝업(UE STextEntryPopup): 판 여백 10·레이블 뒤 4.
// - 끌기 장식(UE FDecoratedDragDropOp): 아이콘 칸 여백 3.
inline constexpr float NotificationCornerRadius = 5.0f;
inline constexpr float NotificationColumnGap = 10.0f;
inline constexpr float NotificationRowGap = 10.0f;
inline constexpr float NotificationButtonRowGap = 5.0f;
inline constexpr float NotificationListRightOffset = 15.0f;
inline constexpr float NotificationListBottomOffset = 20.0f;
inline constexpr float SectionHeaderContentPadding = 5.0f;
inline constexpr float TextEntryPopupPadding = 10.0f;
inline constexpr MetricKey<float> NotificationCornerRadiusMetric{
    "Notification.CornerRadius", 17, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationCornerRadius; }};
inline constexpr MetricKey<float> NotificationColumnGapMetric{
    "Notification.ColumnGap", 18, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationColumnGap; }};
inline constexpr MetricKey<float> NotificationRowGapMetric{
    "Notification.RowGap", 19, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationRowGap; }};
inline constexpr MetricKey<float> NotificationRowBottomPaddingMetric{
    "Notification.RowBottomPadding", 20, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> NotificationButtonRowGapMetric{
    "Notification.ButtonRowGap", 21, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationButtonRowGap; }};
inline constexpr MetricKey<float> NotificationButtonGapMetric{
    "Notification.ButtonGap", 22, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> NotificationListRightOffsetMetric{
    "NotificationList.RightOffset", 23, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationListRightOffset; }};
inline constexpr MetricKey<float> NotificationListBottomOffsetMetric{
    "NotificationList.BottomOffset", 24, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return NotificationListBottomOffset; }};
inline constexpr MetricKey<float> SectionHeaderContentPaddingMetric{
    "SectionHeader.ContentPadding", 25, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return SectionHeaderContentPadding; }};
inline constexpr MetricKey<float> TextEntryPopupPaddingMetric{
    "TextEntryPopup.Padding", 26, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return TextEntryPopupPadding; }};
inline constexpr MetricKey<float> TextEntryPopupLabelGapMetric{
    "TextEntryPopup.LabelGap", 27, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> DragDecoratorIconGapMetric{
    "DragDecorator.IconGap", 28, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xSmall; }};
inline constexpr MetricKey<Vec4> NotificationPaddingMetric{
    "Notification.Padding", 9, MetricOwner::CoreStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xLarge, m.spacing.medium, m.spacing.xLarge, m.spacing.medium};
    }};

// UWS2c 공개 API 기본값이다(Docs/Design/UiToolkit 42.7절 UWS2c).
// - 스크롤 막대 둘레 여백 2 — ScrollView(UE SScrollBox ScrollBarPadding 기본 2)와 ListView(UE
//   SListView ScrollBarPadding은 0이고 막대 자신의 SScrollBar::DefaultUniformPadding 2 —
//   SScrollBar.h 39행, STableViewBase.cpp 189행)가 함께 쓴다. 결과는 둘 다 막대 둘레 2다.
// - 펼침 화살표 들여쓰기 10(UE SExpanderArrow IndentAmount 기본).
// - 툴팁: 커서 기준 (12, 16)(이전 Rocks 값 — UE ToolTipOffsetFromMouse는 5.8에서 쓰이지 않는다),
//   소유자 아래 간격 2.
inline constexpr float ExpanderDefaultIndent = 10.0f;
inline constexpr float ToolTipCursorOffsetX = 12.0f;
inline constexpr float ToolTipCursorOffsetY = 16.0f;
inline constexpr MetricKey<float> ScrollBarPaddingMetric{
    "ScrollBar.Padding", 29, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> ExpanderArrowIndentMetric{
    "ExpanderArrow.Indent", 30, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return ExpanderDefaultIndent; }};
inline constexpr MetricKey<float> ToolTipCursorOffsetXMetric{
    "ToolTip.CursorOffsetX", 31, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return ToolTipCursorOffsetX; }};
inline constexpr MetricKey<float> ToolTipCursorOffsetYMetric{
    "ToolTip.CursorOffsetY", 32, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return ToolTipCursorOffsetY; }};
inline constexpr MetricKey<float> ToolTipOwnerGapMetric{
    "ToolTip.OwnerGap", 33, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
// 세그먼트 아이콘·글자 사이 간격 8(UE SSegmentedControl RebuildChildren SSpacer — 위젯 코드 값,
// 42.7절 UWS2c2). 칸 여백·바탕은 SegmentedControlStyle(키 "SegmentedControl")이다.
inline constexpr MetricKey<float> SegmentedControlIconTextSpacingMetric{
    "SegmentedControl.IconTextSpacing", 34, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.medium; }};

// UWS3a1 대화상자다(Docs/Design/UiToolkit 42.7절 UWS3a1 — ToolElements 부품이라 EditorStyle 몫).
// - CustomDialog: UE SCustomDialog 기본 RootPadding 4·ButtonAreaPadding (20, 16, 0, 0)·
//   ContentAreaPadding 0, 아이콘 뒤 8(CreateContentBox SBox Padding(0, 0, 8, 0)), 단추 앞
//   8(StandardDialog.SlotPadding (8, 0, 0, 0)).
// - MessageDialog: UE SChoiceDialog 바탕 16·단추 줄 위 32·글자 앞 16, 복사 단추 내용
//   2(ContentPadding(2)), Apply to All 앞 16(Padding(16, 0, 0, 0)).
inline constexpr float CustomDialogButtonAreaLeft = 20.0f;
inline constexpr float MessageDialogButtonAreaTop = 32.0f;
inline constexpr MetricKey<float> CustomDialogIconGapMetric{
    "CustomDialog.IconGap", 35, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.medium; }};
inline constexpr MetricKey<float> CustomDialogButtonGapMetric{
    "CustomDialog.ButtonGap", 36, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.medium; }};
inline constexpr MetricKey<float> MessageDialogCopyButtonPaddingMetric{
    "MessageDialog.CopyButtonPadding", 37, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> MessageDialogApplyToAllGapMetric{
    "MessageDialog.ApplyToAllGap", 38, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xLarge; }};
inline constexpr MetricKey<Vec4> CustomDialogRootPaddingMetric{
    "CustomDialog.RootPadding", 10, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.medium, m.spacing.medium, m.spacing.medium, m.spacing.medium};
    }};
inline constexpr MetricKey<Vec4> CustomDialogButtonAreaPaddingMetric{
    "CustomDialog.ButtonAreaPadding", 11, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{CustomDialogButtonAreaLeft, m.spacing.xLarge, 0.0f, 0.0f};
    }};
inline constexpr MetricKey<Vec4> CustomDialogContentAreaPaddingMetric{
    "CustomDialog.ContentAreaPadding", 12, MetricOwner::EditorStyle,
    [](const StyleMetrics&) noexcept { return Vec4{}; }};
inline constexpr MetricKey<Vec4> MessageDialogPaddingMetric{
    "MessageDialog.Padding", 13, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xLarge, m.spacing.xLarge, m.spacing.xLarge, m.spacing.xLarge};
    }};
inline constexpr MetricKey<Vec4> MessageDialogButtonAreaPaddingMetric{
    "MessageDialog.ButtonAreaPadding", 14, MetricOwner::EditorStyle,
    [](const StyleMetrics&) noexcept {
        return Vec4{0.0f, MessageDialogButtonAreaTop, 0.0f, 0.0f};
    }};
inline constexpr MetricKey<Vec4> MessageDialogContentAreaPaddingMetric{
    "MessageDialog.ContentAreaPadding", 15, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return Vec4{m.spacing.xLarge, 0.0f, 0.0f, 0.0f}; }};

// UWS3a2 단축키 칸·단축키 표다(Docs/Design/UiToolkit 42.7절 UWS3a2 — EditorStyle 몫).
// - ChordEditBox: 칸 바탕 반경 4·여백 (4, 2, 2, 2)(입력 상자 모양 — UE는 SEditableTextBox 안에
//   그린다), 지우기 단추 칸 (2, 0, 2, 0)(UE SChordEditBox.cpp 84–97행), 충돌 팝업 판 (8, 6, 8, 6)·
//   문구와 단추 줄 사이·체크와 글자 사이 간격 4(Rocks 견본 값 — 자식 사이에만).
// - CommandBindingTable: 묶음 머리·명령 행 안 여백 (0, 1, 4, 1)·범주 띠 안 여백 (0, 1, 4, 1)
//   (왼쪽은 PropertyGrid 펼침 칸 여백이 맡는다 — UiToolkit 34.7절 개정 6), 깊이 띠 한 단계 폭
//   16(UE SDetailRowIndent), 위 줄 간격 4(Rocks 견본 값), chord 칸 사이 (1, 0, 9, 0)(UE
//   InputBindingEditorModule 402–449행), 확인 팝업 판 (8, 6, 8, 6)·문구와 단추 줄 사이·단추
//   사이 간격 6(자식 사이에만).
inline constexpr float ChordPopupPanelPaddingY = 6.0f;
inline constexpr float BindingChordGapRight = 9.0f;
inline constexpr float BindingConfirmGap = 6.0f;
inline constexpr MetricKey<float> ChordEditBoxCornerRadiusMetric{
    "ChordEditBox.CornerRadius", 39, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.control; }};
inline constexpr MetricKey<float> ChordEditBoxConflictGapMetric{
    "ChordEditBox.ConflictGap", 40, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> CommandBindingTableBundleIndentMetric{
    "CommandBindingTable.BundleIndent", 41, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xLarge; }};
inline constexpr MetricKey<float> CommandBindingTableTopGapMetric{
    "CommandBindingTable.TopGap", 42, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> CommandBindingTableConfirmGapMetric{
    "CommandBindingTable.ConfirmGap", 43, MetricOwner::EditorStyle,
    [](const StyleMetrics&) noexcept { return BindingConfirmGap; }};
inline constexpr MetricKey<Vec4> ChordEditBoxPaddingMetric{
    "ChordEditBox.Padding", 16, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.medium, m.spacing.xxSmall, m.spacing.xxSmall, m.spacing.xxSmall};
    }};
inline constexpr MetricKey<Vec4> ChordEditBoxClearPaddingMetric{
    "ChordEditBox.ClearPadding", 17, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xxSmall, 0.0f, m.spacing.xxSmall, 0.0f};
    }};
inline constexpr MetricKey<Vec4> ChordEditBoxConflictPaddingMetric{
    "ChordEditBox.ConflictPadding", 18, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.medium, ChordPopupPanelPaddingY, m.spacing.medium,
                    ChordPopupPanelPaddingY};
    }};
inline constexpr MetricKey<Vec4> CommandBindingTableRowPaddingMetric{
    "CommandBindingTable.RowPadding", 19, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{0.0f, m.spacing.hairline, m.spacing.small, m.spacing.hairline};
    }};
inline constexpr MetricKey<Vec4> CommandBindingTableHeaderPaddingMetric{
    "CommandBindingTable.HeaderPadding", 20, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{0.0f, m.spacing.hairline, m.spacing.small, m.spacing.hairline};
    }};
inline constexpr MetricKey<Vec4> CommandBindingTableChordGapMetric{
    "CommandBindingTable.ChordGap", 21, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.hairline, 0.0f, BindingChordGapRight, 0.0f};
    }};
inline constexpr MetricKey<Vec4> CommandBindingTableConfirmPaddingMetric{
    "CommandBindingTable.ConfirmPadding", 22, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.medium, ChordPopupPanelPaddingY, m.spacing.medium,
                    ChordPopupPanelPaddingY};
    }};

// UWS3a3 경로 표시·변환 입력·시간 막대다(Docs/Design/UiToolkit 42.7절 UWS3a3 — EditorStyle 몫).
// - Breadcrumb: 조각 버튼 안 여백 (4, 0, 4, 0)(UE SBreadcrumbTrail ButtonContentPadding — UE 기본
//   (4, 2)의 가로 값, 세로는 구분 화살표 16 높이에 맞춘 기존 값 0).
// - TransformInputBox: 이름 칸 오른쪽 여백 2(UE ComponentTransformDetails 240행), 행 사이 2(디테일
//   행 1px 선 대신 — 혼자 쓰는 변환 입력).
// - Timeline: 바탕 반경 2, 눈금 기준선과 표지 막대 사이 3(Rocks 견본 값).
inline constexpr MetricKey<float> TransformInputBoxRowGapMetric{
    "TransformInputBox.RowGap", 44, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> TimelineCornerRadiusMetric{
    "Timeline.CornerRadius", 45, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.small; }};
inline constexpr MetricKey<float> TimelineMarkGapMetric{
    "Timeline.MarkGap", 46, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xSmall; }};
// UE SBreadcrumbTrail ButtonContentPadding 세로 2와 다르다 — 조각 높이를 구분 화살표 16에
// 맞춘다(Docs/Design/UiToolkit 42.7절 UWS3a3).
inline constexpr float BreadcrumbButtonPaddingY = 0.0f;
inline constexpr MetricKey<Vec4> BreadcrumbButtonPaddingMetric{
    "Breadcrumb.ButtonPadding", 23, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.small, BreadcrumbButtonPaddingY, m.spacing.small,
                    BreadcrumbButtonPaddingY};
    }};
inline constexpr MetricKey<Vec4> TransformInputBoxNamePaddingMetric{
    "TransformInputBox.NamePadding", 24, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return Vec4{0.0f, 0.0f, m.spacing.xxSmall, 0.0f}; }};

// UWS3b1 필터 막대다(Docs/Design/UiToolkit 42.7절 UWS3b1 — EditorStyle 몫).
// - 칩·줄 사이 4(small — Rocks 값, 가로·세로 같다. UE 기본 칩 모양 Default는 칸 네 변 3이라 칩
//   사이 6이고 바깥에도 3이 붙는다 — SBasicFilterBar.h 961–963행. Rocks는 칩 사이에만 두고 단계
//   값으로 맞춘다).
// - 띠와 글자 사이 4(UE SFilter GetFilterNamePadding (4, 1, 4, 1)의 왼쪽).
// - 칩 안 여백 (1, 1, 4, 1)(UE 칩 바탕 SBorder Padding 1에 글자 오른쪽 4 — 띠는 바탕 안쪽 1에
//   붙는다).
inline constexpr MetricKey<float> FilterBarSpacingMetric{
    "FilterBar.Spacing", 47, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> FilterBarChipLabelGapMetric{
    "FilterBar.ChipLabelGap", 48, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
// UWS3b2 디테일 격자다(Docs/Design/UiToolkit 42.7절 UWS3b2 — EditorStyle 몫, 35.3절 표).
// - 화살표 왼쪽 2·이름 왼쪽 2·이름 뒤 확장 왼쪽 4(UE ComponentTransformDetails 253행)·범주 이름
//   왼쪽 4·범주 행 아래 1·원소 이름 "Index"와 "[n]" 사이 3·원소 메뉴 단추 앞 2(UE SimpleComboButton
//   여백 2).
// - 검색 줄 네 변 6(단계 밖 값 — UE SDetailsView.cpp 314행 Padding(6)은 검색 상자 칸 네 변이고
//   뒤 칸(보기 설정 등)은 0이다. 보기 설정 단추 오른쪽 끝 6은 Rocks 값).
// - 값 칸 (12, 0, 2, 0)·오른쪽 열 단추 (2, 0, 2, 0)(UE DetailsView.ExtensionToolBar.Button
//   NormalPadding 2)·표 (0, 0, 0, 1)(UE DetailsViewStyle.h 311행 TablePaddingWithNoScrollbar)·빈
//   결과 문구 (2, 24, 2, 2)(UE SDetailsView.cpp 490행 — 위 24는 단계 밖 값).
inline constexpr float PropertyGridSearchPaddingValue = 6.0f;
inline constexpr float PropertyGridEmptyMessageTop = 24.0f;
inline constexpr MetricKey<float> PropertyGridExpanderPaddingMetric{
    "PropertyGrid.ExpanderPadding", 49, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> PropertyGridNamePaddingMetric{
    "PropertyGrid.NamePadding", 50, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> PropertyGridNameExtensionPaddingMetric{
    "PropertyGrid.NameExtensionPadding", 51, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> PropertyGridCategoryNamePaddingMetric{
    "PropertyGrid.CategoryNamePadding", 52, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> PropertyGridCategoryBottomPaddingMetric{
    "PropertyGrid.CategoryBottomPadding", 53, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.hairline; }};
inline constexpr MetricKey<float> PropertyGridSearchPaddingMetric{
    "PropertyGrid.SearchPadding", 54, MetricOwner::EditorStyle,
    [](const StyleMetrics&) noexcept { return PropertyGridSearchPaddingValue; }};
inline constexpr MetricKey<float> PropertyGridIndexGapMetric{
    "PropertyGrid.IndexGap", 55, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xSmall; }};
inline constexpr MetricKey<float> PropertyGridElementMenuGapMetric{
    "PropertyGrid.ElementMenuGap", 56, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};

// PS2 벡터 입력 칸 축 막대와 글자 사이다(Docs/Design/UiToolkit 52.4절). 성분 칸 글자는 막대 여백
// x + 막대 폭 + 이 값에서 시작한다. UE는 3이고(SVectorInputBox LabelPadding 3 + NarrowDecorator
// 2, SSpinBox Inset 1 + TextPadding 7) 사용자 확인으로 5로 넓힌 단계 밖 값이다.
inline constexpr float VectorInputAxisBarTextGapValue = 5.0f;
inline constexpr MetricKey<float> VectorInputAxisBarTextGapMetric{
    "VectorInputBox.AxisBarTextGap", 57, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return VectorInputAxisBarTextGapValue; }};
// 곡선 화면의 키 시간 칸과 값 칸 사이다(Docs/Design/UiToolkit 53.12.5절).
inline constexpr MetricKey<float> CurveKeyFieldsSpacingMetric{
    "CurveKeyFields.Spacing", 58, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
// 분포 값 칸의 방식 단추와 값, 이름과 값 사이다(Docs/Design/UiToolkit 53.12.7절 — UE 5).
inline constexpr MetricKey<float> DistributionLabelGapMetric{
    "DistributionValueBox.LabelGap", 59, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
// 한 줄에 놓인 최소와 최대 사이다(UE 10).
inline constexpr MetricKey<float> DistributionEndGapMetric{
    "DistributionValueBox.EndGap", 60, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.medium; }};
// 최소 줄과 최대 줄, 곡선 미리보기 사이다(UE 3).
inline constexpr MetricKey<float> DistributionRowGapMetric{
    "DistributionValueBox.RowGap", 61, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xSmall; }};
// 디테일 격자의 경고 줄이다(Docs/Design/UiToolkit 35.21절): 아이콘과 글 사이, 줄의 여백(오른쪽과
// 아래에만 둔다 — 왼쪽은 이름에 맞추고 위는 열 부분의 여백으로 충분하다).
inline constexpr MetricKey<float> PropertyGridWarningIconGapMetric{
    "PropertyGrid.WarningIconGap", 62, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<Vec4> PropertyGridWarningPaddingMetric{
    "PropertyGrid.WarningPadding", 30, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{0.0f, 0.0f, m.spacing.small, m.spacing.small};
    }};
inline constexpr MetricKey<Vec4> PropertyGridValuePaddingMetric{
    "PropertyGrid.ValuePadding", 26, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.large, 0.0f, m.spacing.xxSmall, 0.0f};
    }};
inline constexpr MetricKey<Vec4> PropertyGridRightPaddingMetric{
    "PropertyGrid.RightPadding", 27, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xxSmall, 0.0f, m.spacing.xxSmall, 0.0f};
    }};
inline constexpr MetricKey<Vec4> PropertyGridTablePaddingMetric{
    "PropertyGrid.TablePadding", 28, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return Vec4{0.0f, 0.0f, 0.0f, m.spacing.hairline}; }};
inline constexpr MetricKey<Vec4> PropertyGridEmptyMessagePaddingMetric{
    "PropertyGrid.EmptyMessagePadding", 29, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.xxSmall, PropertyGridEmptyMessageTop, m.spacing.xxSmall,
                    m.spacing.xxSmall};
    }};
// 디테일 격자의 구획 단추 줄이다(Docs/Design/UiToolkit 35.24절 — UE SDetailsView.cpp 413행 줄 여백
// (8, 2, 8, 7)과 InnerSlotPadding 4). 아래 7은 단계 밖 값이다.
inline constexpr float PropertyGridSectionPaddingBottom = 7.0f;
inline constexpr MetricKey<float> PropertyGridSectionGapMetric{
    "PropertyGrid.SectionGap", 63, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<Vec4> PropertyGridSectionPaddingMetric{
    "PropertyGrid.SectionPadding", 31, MetricOwner::EditorStyle,
    [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.small * 2, m.spacing.xxSmall, m.spacing.small * 2,
                    PropertyGridSectionPaddingBottom};
    }};
inline constexpr MetricKey<Vec4> FilterBarChipPaddingMetric{
    "FilterBar.ChipPadding", 25, MetricOwner::EditorStyle, [](const StyleMetrics& m) noexcept {
        return Vec4{m.spacing.hairline, m.spacing.hairline, m.spacing.small, m.spacing.hairline};
    }};

// 형식별 키 표다. 새 키는 끝에 더하고 index를 표 위치로 둔다.
inline constexpr const MetricKey<float>* FloatMetricKeyTable[] = {
    &SpacingHairlineMetric,
    &SpacingXXSmallMetric,
    &SpacingXSmallMetric,
    &SpacingSmallMetric,
    &SpacingMediumMetric,
    &SpacingLargeMetric,
    &SpacingXLargeMetric,
    &RadiusSmallMetric,
    &RadiusMediumMetric,
    &RadiusControlMetric,
    &RadiusLargeMetric,
    // UWS2a 입력 부품.
    &ErrorTextCornerRadiusMetric,
    &SearchBoxResultButtonPaddingMetric,
    &NumericEntryLabelCornerRadiusMetric,
    &SuggestionPopupPaddingMetric,
    &EditableComboButtonPaddingMetric,
    &EditableComboSlotPaddingMetric,
    // UWS2b 팝업·알림·표시 부품.
    &NotificationCornerRadiusMetric,
    &NotificationColumnGapMetric,
    &NotificationRowGapMetric,
    &NotificationRowBottomPaddingMetric,
    &NotificationButtonRowGapMetric,
    &NotificationButtonGapMetric,
    &NotificationListRightOffsetMetric,
    &NotificationListBottomOffsetMetric,
    &SectionHeaderContentPaddingMetric,
    &TextEntryPopupPaddingMetric,
    &TextEntryPopupLabelGapMetric,
    &DragDecoratorIconGapMetric,
    // UWS2c 공개 API 기본값.
    &ScrollBarPaddingMetric,
    &ExpanderArrowIndentMetric,
    &ToolTipCursorOffsetXMetric,
    &ToolTipCursorOffsetYMetric,
    &ToolTipOwnerGapMetric,
    &SegmentedControlIconTextSpacingMetric,
    // UWS3a1 대화상자.
    &CustomDialogIconGapMetric,
    &CustomDialogButtonGapMetric,
    &MessageDialogCopyButtonPaddingMetric,
    &MessageDialogApplyToAllGapMetric,
    // UWS3a2 단축키 칸·단축키 표.
    &ChordEditBoxCornerRadiusMetric,
    &ChordEditBoxConflictGapMetric,
    &CommandBindingTableBundleIndentMetric,
    &CommandBindingTableTopGapMetric,
    &CommandBindingTableConfirmGapMetric,
    // UWS3a3 경로 표시·변환 입력·시간 막대.
    &TransformInputBoxRowGapMetric,
    &TimelineCornerRadiusMetric,
    &TimelineMarkGapMetric,
    // UWS3b1 필터 막대.
    &FilterBarSpacingMetric,
    &FilterBarChipLabelGapMetric,
    // UWS3b2 디테일 격자.
    &PropertyGridExpanderPaddingMetric,
    &PropertyGridNamePaddingMetric,
    &PropertyGridNameExtensionPaddingMetric,
    &PropertyGridCategoryNamePaddingMetric,
    &PropertyGridCategoryBottomPaddingMetric,
    &PropertyGridSearchPaddingMetric,
    &PropertyGridIndexGapMetric,
    &PropertyGridElementMenuGapMetric,
    // PS2 벡터 입력 칸.
    &VectorInputAxisBarTextGapMetric,
    // UH7c 곡선 키 칸.
    &CurveKeyFieldsSpacingMetric,
    // UH7e 분포 값 칸.
    &DistributionLabelGapMetric,
    &DistributionEndGapMetric,
    &DistributionRowGapMetric,
    // 디테일 격자의 경고 줄.
    &PropertyGridWarningIconGapMetric,
    // 디테일 격자의 구획 단추 줄.
    &PropertyGridSectionGapMetric,
};
inline constexpr const MetricKey<Vec4>* MarginMetricKeyTable[] = {
    &MenuLabelPaddingMetric,
    &MenuLabelContentPaddingMetric,
    // UWS2a 입력 부품.
    &ErrorTextPaddingMetric,
    &SearchBoxResultTextPaddingMetric,
    &NumericEntryLabelPaddingMetric,
    &NumericEntryTogglePaddingMetric,
    &NumericEntryLabelTextPaddingMetric,
    &VectorInputLabelPaddingMetric,
    &SuggestionRowPaddingMetric,
    // UWS2b 팝업·알림·표시 부품.
    &NotificationPaddingMetric,
    // UWS3a1 대화상자.
    &CustomDialogRootPaddingMetric,
    &CustomDialogButtonAreaPaddingMetric,
    &CustomDialogContentAreaPaddingMetric,
    &MessageDialogPaddingMetric,
    &MessageDialogButtonAreaPaddingMetric,
    &MessageDialogContentAreaPaddingMetric,
    // UWS3a2 단축키 칸·단축키 표.
    &ChordEditBoxPaddingMetric,
    &ChordEditBoxClearPaddingMetric,
    &ChordEditBoxConflictPaddingMetric,
    &CommandBindingTableRowPaddingMetric,
    &CommandBindingTableHeaderPaddingMetric,
    &CommandBindingTableChordGapMetric,
    &CommandBindingTableConfirmPaddingMetric,
    // UWS3a3 경로 표시·변환 입력.
    &BreadcrumbButtonPaddingMetric,
    &TransformInputBoxNamePaddingMetric,
    // UWS3b1 필터 막대.
    &FilterBarChipPaddingMetric,
    // UWS3b2 디테일 격자.
    &PropertyGridValuePaddingMetric,
    &PropertyGridRightPaddingMetric,
    &PropertyGridTablePaddingMetric,
    &PropertyGridEmptyMessagePaddingMetric,
    // 디테일 격자의 경고 줄.
    &PropertyGridWarningPaddingMetric,
    // 디테일 격자의 구획 단추 줄.
    &PropertyGridSectionPaddingMetric,
};

inline constexpr usize FloatMetricKeyCount =
    sizeof(FloatMetricKeyTable) / sizeof(FloatMetricKeyTable[0]);
inline constexpr usize MarginMetricKeyCount =
    sizeof(MarginMetricKeyTable) / sizeof(MarginMetricKeyTable[0]);

// 단계 항목은 float 표의 앞자리에 단계 순번대로 있다(기본값 해석이 순번으로 단계를 맞춘다).
static_assert(FloatMetricKeyCount >= StyleMetricStepCount);

// 형식별 표를 돌려준다(시험·등록·host 해석이 돈다).
template <typename T>
struct MetricKeys;

template <>
struct MetricKeys<float> {
    static constexpr const MetricKey<float>* const* Begin() noexcept {
        return FloatMetricKeyTable;
    }

    static constexpr usize Count = FloatMetricKeyCount;
};

template <>
struct MetricKeys<Vec4> {
    static constexpr const MetricKey<Vec4>* const* Begin() noexcept {
        return MarginMetricKeyTable;
    }

    static constexpr usize Count = MarginMetricKeyCount;
};

// 표의 모든 키가 비어 있지 않고 index가 표 위치와 같으면 true다.
template <typename T>
constexpr bool MetricKeyTableConsistent() noexcept {
    for (usize i = 0; i < MetricKeys<T>::Count; ++i) {
        const MetricKey<T>* key = MetricKeys<T>::Begin()[i];
        if (!key || key->index != i || key->name.IsEmpty() || !key->defaultValue) {
            return false;
        }
    }

    return true;
}

static_assert(MetricKeyTableConsistent<float>() && MetricKeyTableConsistent<Vec4>());

// 네 변이 같은 여백이다(float 키를 여백 칸에 넣는 부품).
constexpr Vec4 UniformMetricPadding(float value) noexcept {
    return {value, value, value, value};
}

// 네 변 모두 유한한 0 이상이면 true다(공개 API의 명시 여백 검사).
inline bool IsValidMetricPadding(const Vec4& padding) noexcept {
    return padding.IsFinite() && padding.x >= 0 && padding.y >= 0 && padding.z >= 0 &&
           padding.w >= 0;
}

// 기본 단계에서의 키 값이다(등록부 없는 부품·시험의 기준값).
template <typename T>
T DefaultMetricValue(const MetricKey<T>& key) noexcept {
    return key.defaultValue(DefaultStyleMetrics());
}

} // namespace rocks::ui
