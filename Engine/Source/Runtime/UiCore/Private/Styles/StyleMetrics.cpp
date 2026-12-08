#include <UiCore/Styles/StyleMetrics.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 순번 step의 칸이다(간격 7개 다음 반경 4개). 범위 밖은 nullptr이다. Metrics는 const 여부만 다른
// StyleMetrics다.
template <typename Metrics>
auto StepSlot(Metrics& metrics, usize step) noexcept -> decltype(&metrics.spacing.hairline) {
    decltype(&metrics.spacing.hairline) const slots[StyleMetricStepCount] = {
        &metrics.spacing.hairline, &metrics.spacing.xxSmall, &metrics.spacing.xSmall,
        &metrics.spacing.small,    &metrics.spacing.medium,  &metrics.spacing.large,
        &metrics.spacing.xLarge,   &metrics.radius.small,    &metrics.radius.medium,
        &metrics.radius.control,   &metrics.radius.large,
    };
    return step < StyleMetricStepCount ? slots[step] : nullptr;
}

} // namespace

bool StyleMetrics::IsValid() const noexcept {
    for (usize step = 0; step < StyleMetricStepCount; ++step) {
        const float value = StyleMetricStep(*this, step);
        if (!math::IsFinite(value) || value < 0.0f) {
            return false;
        }

        // 묶음의 첫 단계가 아니면 앞 단계보다 작지 않아야 한다.
        const bool groupStart = step == 0 || step == StyleSpacingStepCount;
        if (!groupStart && value < StyleMetricStep(*this, step - 1)) {
            return false;
        }
    }

    return true;
}

float StyleMetricStep(const StyleMetrics& metrics, usize step) noexcept {
    const float* slot = StepSlot(metrics, step);
    return slot ? *slot : 0.0f;
}

void SetStyleMetricStep(StyleMetrics& metrics, usize step, float value) noexcept {
    if (float* slot = StepSlot(metrics, step)) {
        *slot = value;
    }
}

} // namespace rocks::ui
