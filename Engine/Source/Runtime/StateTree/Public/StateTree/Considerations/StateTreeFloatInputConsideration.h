#pragma once

#include <CurveAssets/FloatCurveSource.h>
#include <Meta/Annotations.h>
#include <StateTree/Considerations/StateTreeFloatInputConsiderationInstanceData.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// input이 구간의 어디쯤인지를 [0, 1] 비율로 바꾸고 응답 곡선에 넣은 값이 점수다(UE
// FStateTreeFloatInputConsideration).
//
// 사용 예: 가까울수록 높은 근접 공격 점수: input에 거리(cm)를 묶고 interval = (100, 500),
// responseCurve는 비율 0에서 1, 비율 1에서 0으로 내려가는 곡선.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeFloatInputConsideration final : public StateTreeConsideration {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeFloatInputConsideration(Allocator& allocator) noexcept
        : StateTreeConsideration(allocator), responseCurve(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeFloatInputConsiderationInstanceData instance;
    // 비율 → 점수다. 키가 없으면 비율이 그대로 점수다. 컴파일이 복사하므로 곡선 에셋을 고치면 다시
    // 컴파일해야 보인다(Docs/Design/StateTree 11.6절 SRD98).
    ROCKS_PROPERTY(Edit, Category = "Response") FloatCurveSource responseCurve;
};

} // namespace rocks
