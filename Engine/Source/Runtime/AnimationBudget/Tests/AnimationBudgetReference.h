#pragma once

#include <AnimationBudget/AnimationBudgetParameters.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

namespace rocks::animation_budget_test {

// UE CalculateWorkDistributionAndQueue가 정하는 간격 하나다.
struct ReferenceRate {
    int32 rate = 0;
    bool interpolates = false;
};

// 중요한 차례로 놓인 컴포넌트의 입력이다.
struct ReferenceComponent {
    float costMs = 0.0f;
    bool neverSkip = false;
    bool prefersInterpolation = true;
};

// UE 5.8 FAnimationBudgetAllocator::CalculateWorkDistributionAndQueue에서 원하는 간격
// (DesiredTickRate)을 정하는 부분을 그대로 옮긴 것이다. averageMs는 프레임 사이에 이어지는
// AverageWorkUnitTimeMs다. MaxTickRate와 배분이 정한 상한을 넘는 값만 자른다(문서 2.2절).
void ReferenceRates(Span<const ReferenceComponent> components,
                    const AnimationBudgetParameters& parameters, float deltaSeconds,
                    float externalMs, float& averageMs, Array<ReferenceRate>& rates) noexcept;

} // namespace rocks::animation_budget_test
