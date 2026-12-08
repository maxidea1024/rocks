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
// - 오류 글자 여백 (3, 0, 3, 0)·반경 3: UE SErrorText·SErrorHint·SEditableTextBox 오류 팝업이 같은
//   값을 쓴다(InlineErrorText·ErrorHint·EditableTextBox 오류 팝업 — 한 키).
// - 검색 상자: 아이콘 앞 4, 결과 글자 (5, 0, 2, 0)·위/아래 단추 내용 좌우 5(UE SSearchBox 62·85·
//   109행).
// - 숫자 칸: 바깥 레이블 여백 (3, 0, 3, 0), 활성 토글 좌우 1, 좁은 색 레이블 글자 (1, 0, 6, 0)·
//   바탕 반경 3(UE SNumericEntryBox BuildLabel), 벡터 칸 색 막대 여백 3.
// - 제안 상자: 목록 판 여백 2·행 내용 (4, 1). 편집 콤보: 아이콘 단추 내용 2·칸 여백 1.
inline constexpr float SearchResultLeadingPadding = 5.0f;
inline constexpr float SearchResultButtonPadding = 5.0f;
inline constexpr float NumericLabelTextTrailingPadding = 6.0f;
inline constexpr MetricKey<float> ErrorTextCornerRadiusMetric{
    "ErrorText.CornerRadius", 11, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.medium; }};
inline constexpr MetricKey<float> SearchBoxIconPaddingMetric{
    "SearchBox.IconPadding", 12, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.small; }};
inline constexpr MetricKey<float> SearchBoxResultButtonPaddingMetric{
    "SearchBox.ResultButtonPadding", 13, MetricOwner::CoreStyle,
    [](const StyleMetrics&) noexcept { return SearchResultButtonPadding; }};
inline constexpr MetricKey<float> NumericEntryLabelCornerRadiusMetric{
    "NumericEntry.LabelCornerRadius", 14, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.radius.medium; }};
inline constexpr MetricKey<float> SuggestionPopupPaddingMetric{
    "SuggestionTextBox.PopupPadding", 15, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> EditableComboButtonPaddingMetric{
    "EditableComboBox.ButtonPadding", 16, MetricOwner::CoreStyle,
    [](const StyleMetrics& m) noexcept { return m.spacing.xxSmall; }};
inline constexpr MetricKey<float> EditableComboSlotPaddingMetric{
    "EditableComboBox.SlotPadding", 17, MetricOwner::CoreStyle,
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
    &SearchBoxIconPaddingMetric,
    &SearchBoxResultButtonPaddingMetric,
    &NumericEntryLabelCornerRadiusMetric,
    &SuggestionPopupPaddingMetric,
    &EditableComboButtonPaddingMetric,
    &EditableComboSlotPaddingMetric,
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

// 기본 단계에서의 키 값이다(등록부 없는 부품·시험의 기준값).
template <typename T>
T DefaultMetricValue(const MetricKey<T>& key) noexcept {
    return key.defaultValue(DefaultStyleMetrics());
}

} // namespace rocks::ui
