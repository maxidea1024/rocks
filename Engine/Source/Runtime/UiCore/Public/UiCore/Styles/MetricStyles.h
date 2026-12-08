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

// 형식별 키 표다. 새 키는 끝에 더하고 index를 표 위치로 둔다.
inline constexpr const MetricKey<float>* FloatMetricKeyTable[] = {
    &SpacingHairlineMetric, &SpacingXXSmallMetric, &SpacingXSmallMetric, &SpacingSmallMetric,
    &SpacingMediumMetric,   &SpacingLargeMetric,   &SpacingXLargeMetric, &RadiusSmallMetric,
    &RadiusMediumMetric,    &RadiusControlMetric,  &RadiusLargeMetric,
};
inline constexpr const MetricKey<Vec4>* MarginMetricKeyTable[] = {
    &MenuLabelPaddingMetric,
    &MenuLabelContentPaddingMetric,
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

} // namespace rocks::ui
