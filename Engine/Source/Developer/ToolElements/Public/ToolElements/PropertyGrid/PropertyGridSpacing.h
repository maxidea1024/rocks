#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Styles/MetricStyles.h>

namespace rocks::ui {

// 디테일 격자 여백 묶음이다(Docs/Design/UiToolkit 42.7절 UWS3b2 — 테마 키 "PropertyGrid.*"를 푼
// 값). 격자가 들고 행은 묶을 때(Bind) 읽는다. 길이는 논리 단위(배율 1의 px)다.
// - expanderPadding·namePadding·nameExtensionPadding: 펼침 화살표·편집 조건 왼쪽, 이름 왼쪽, 이름
//   뒤 확장 왼쪽.
// - categoryNamePadding·categoryBottomPadding: 범주·고급 행 이름 왼쪽, 범주 행 아래.
// - searchPadding: 검색 상자의 네 변(보기 설정 단추에는 여백이 없다).
// - indexGap·elementMenuGap: 원소 이름 "Index"와 "[n]" 사이, 원소 메뉴 단추 앞.
// - valuePadding·rightPadding: 값 칸, 오른쪽(되돌리기) 열 단추 칸 여백.
// - warningIconGap·warningPadding: 경고 아이콘과 글 사이, 행 전체 폭 경고 줄의 여백(35.21절).
// - sectionGap·sectionPadding: 구획 단추 사이, 구획 단추 줄의 여백(35.24절).
// - tablePadding·emptyMessagePadding: 트리 칸, 빈 결과 문구 칸 여백.
struct PropertyGridSpacing {
    float expanderPadding = 0;
    float namePadding = 0;
    float nameExtensionPadding = 0;
    float categoryNamePadding = 0;
    float categoryBottomPadding = 0;
    float searchPadding = 0;
    float indexGap = 0;
    float elementMenuGap = 0;
    float warningIconGap = 0;
    float sectionGap = 0;
    Vec4 valuePadding{};
    Vec4 rightPadding{};
    Vec4 warningPadding{};
    Vec4 sectionPadding{};
    Vec4 tablePadding{};
    Vec4 emptyMessagePadding{};
    bool operator==(const PropertyGridSpacing&) const noexcept = default;
};

// 칸이 모두 유한이고 0 이상인지다(행은 묶을 때 쓰므로 기억하기 전에 본다 — 42.7절 UWS3b2).
inline bool IsValidPropertyGridSpacing(const PropertyGridSpacing& spacing) noexcept {
    const float lengths[] = {spacing.expanderPadding,
                             spacing.namePadding,
                             spacing.nameExtensionPadding,
                             spacing.categoryNamePadding,
                             spacing.categoryBottomPadding,
                             spacing.searchPadding,
                             spacing.indexGap,
                             spacing.elementMenuGap,
                             spacing.warningIconGap,
                             spacing.sectionGap};
    for (const float length : lengths) {
        if (!(length >= 0) || !math::IsFinite(length)) {
            return false;
        }
    }

    const Vec4 paddings[] = {spacing.valuePadding,   spacing.rightPadding,
                             spacing.warningPadding, spacing.sectionPadding,
                             spacing.tablePadding,   spacing.emptyMessagePadding};
    for (const Vec4& padding : paddings) {
        if (!padding.IsFinite() || padding.x < 0 || padding.y < 0 || padding.z < 0 ||
            padding.w < 0) {
            return false;
        }
    }

    return true;
}

// metric(키)로 키마다 값을 풀어 묶음을 만든다(예: [](const auto& key) { return
// DefaultMetricValue(key); }, Element::FindMetric, UiHostServices::Metric).
template <typename Resolve>
PropertyGridSpacing ResolvePropertyGridSpacing(const Resolve& metric) noexcept {
    PropertyGridSpacing spacing;
    spacing.expanderPadding = metric(PropertyGridExpanderPaddingMetric);
    spacing.namePadding = metric(PropertyGridNamePaddingMetric);
    spacing.nameExtensionPadding = metric(PropertyGridNameExtensionPaddingMetric);
    spacing.categoryNamePadding = metric(PropertyGridCategoryNamePaddingMetric);
    spacing.categoryBottomPadding = metric(PropertyGridCategoryBottomPaddingMetric);
    spacing.searchPadding = metric(PropertyGridSearchPaddingMetric);
    spacing.indexGap = metric(PropertyGridIndexGapMetric);
    spacing.elementMenuGap = metric(PropertyGridElementMenuGapMetric);
    spacing.warningIconGap = metric(PropertyGridWarningIconGapMetric);
    spacing.sectionGap = metric(PropertyGridSectionGapMetric);
    spacing.sectionPadding = metric(PropertyGridSectionPaddingMetric);
    spacing.valuePadding = metric(PropertyGridValuePaddingMetric);
    spacing.rightPadding = metric(PropertyGridRightPaddingMetric);
    spacing.warningPadding = metric(PropertyGridWarningPaddingMetric);
    spacing.tablePadding = metric(PropertyGridTablePaddingMetric);
    spacing.emptyMessagePadding = metric(PropertyGridEmptyMessagePaddingMetric);
    return spacing;
}

} // namespace rocks::ui
