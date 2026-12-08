#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// 간격 단계다(Docs/Design/UiToolkit 42.2절). 값은 배율 전 레이아웃 단위다. 이름 순서대로 줄지
// 않는다(같은 값은 허용 — 밀도 프리셋에서 겹칠 수 있다).
struct StyleSpacing {
    float hairline = 1.0f;
    float xxSmall = 2.0f;
    float xSmall = 3.0f;
    float small = 4.0f;
    float medium = 8.0f;
    float large = 12.0f;
    float xLarge = 16.0f;
    bool operator==(const StyleSpacing&) const noexcept = default;
};

// 모서리 반경 단계다(42.2절). control은 UE Starship 컨트롤 반경(CoreStyleConstants::
// InputFocusRadius 4 — 버튼·입력 상자·콤보·툴팁)이다.
struct StyleRadius {
    float small = 2.0f;
    float medium = 3.0f;
    float control = 4.0f;
    float large = 8.0f;
    bool operator==(const StyleRadius&) const noexcept = default;
};

// 여백·반경 단계 묶음이다(42.2절). 스타일 struct(ButtonStyle 등)와 metric 키(MetricStyles.h)의
// 기본값이 이 단계로 정해진다. 다른 단계로 집합을 만들면(AddCoreStyles(styles, metrics)) 모든
// 부품의 여백이 함께 바뀐다(밀도).
//
// 사용 예:
//   StyleMetrics compact = DefaultStyleMetrics();
//   compact.spacing.medium = 6.0f;
//   if (!compact.IsValid()) { ... }
//   auto registry = CreateStandardStyleRegistry(allocator, compact);
struct StyleMetrics {
    StyleSpacing spacing;
    StyleRadius radius;

    // 모든 단계가 유한하고 0 이상이며, 각 묶음 안에서 이름 순서대로 줄지 않으면 true다.
    ROCKS_UICORE_API bool IsValid() const noexcept;
    bool operator==(const StyleMetrics&) const noexcept = default;
};

// 기본 단계다(UE Starship 값에서 가장 흔한 것 — 42.1절). 기존 스타일 기본값은 이 단계로 만든
// 값이다.
constexpr StyleMetrics DefaultStyleMetrics() noexcept {
    return {};
}

// 밀도 프리셋이다(Docs/Design/UiToolkit 42.6절 — 갤러리 View > Density). hairline·xxSmall과
// 반경은 세 프리셋이 같다.
enum class StyleDensity : uint8 {
    Compact,
    Default,
    Comfortable
};

// 프리셋의 단계다(42.6절 표). 세 값 모두 IsValid다.
//
// 사용 예:
//   auto registry = CreateStandardStyleRegistry(allocator,
//                                               DensityStyleMetrics(StyleDensity::Compact));
constexpr StyleMetrics DensityStyleMetrics(StyleDensity density) noexcept {
    StyleMetrics metrics;
    if (density == StyleDensity::Compact) {
        metrics.spacing.xSmall = 2.0f;
        metrics.spacing.small = 3.0f;
        metrics.spacing.medium = 6.0f;
        metrics.spacing.large = 8.0f;
        metrics.spacing.xLarge = 12.0f;
    } else if (density == StyleDensity::Comfortable) {
        metrics.spacing.xSmall = 4.0f;
        metrics.spacing.small = 6.0f;
        metrics.spacing.medium = 10.0f;
        metrics.spacing.large = 16.0f;
        metrics.spacing.xLarge = 20.0f;
    }

    return metrics;
}

// 단계 수와 순번이다(스타일 집합 단계 항목 "Spacing.*"·"Radius.*"의 순서 — 간격 7개 다음
// 반경 4개).
inline constexpr usize StyleSpacingStepCount = 7;
inline constexpr usize StyleRadiusStepCount = 4;
inline constexpr usize StyleMetricStepCount = StyleSpacingStepCount + StyleRadiusStepCount;

// 순번 step의 값이다. 범위 밖은 0이다.
ROCKS_UICORE_API float StyleMetricStep(const StyleMetrics& metrics, usize step) noexcept;
// 순번 step의 값을 바꾼다. 범위 밖은 무시한다.
ROCKS_UICORE_API void SetStyleMetricStep(StyleMetrics& metrics, usize step, float value) noexcept;

} // namespace rocks::ui
