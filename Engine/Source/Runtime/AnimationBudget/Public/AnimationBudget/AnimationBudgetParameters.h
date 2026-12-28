#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 예산의 설정이다(Docs/Design/AnimationBudget 3.3절 — UE
// FAnimationBudgetAllocatorParameters). 시간은 ms다.
//
//   AnimationBudgetParameters parameters;
//   parameters.budgetMs = 2.0f;
//   parameters.maxSkipRate = 6;
ROCKS_STRUCT(ScriptType)
struct AnimationBudgetParameters {
    ROCKS_GENERATED_BODY()

    // 한 프레임에 pose 계산에 쓸 시간이다.
    ROCKS_PROPERTY(ScriptWritable) float budgetMs = 1.0f;
    // 예산을 넘더라도 이 비율(0–1)만큼은 매 프레임 계산할 몫으로 잡는다.
    ROCKS_PROPERTY(ScriptWritable) float minQuality = 0.0f;
    // pose를 가장 드물게 계산할 때의 간격이다(프레임).
    ROCKS_PROPERTY(ScriptWritable) int32 maxSkipRate = 10;
    // 평균 비용이 새로 잰 값을 따라가는 빠르기다(1/초).
    ROCKS_PROPERTY(ScriptWritable) float workUnitSmoothingSpeed = 5.0f;
    // 예산을 넘을 때 매 프레임 계산하는 수를 줄이는 정도다. 클수록 빨리 준다.
    ROCKS_PROPERTY(ScriptWritable) float fullRateFalloff = 0.8f;
    // 예산을 넘을 때 보간하는 수를 줄이는 정도다.
    ROCKS_PROPERTY(ScriptWritable) float interpolationFalloff = 0.4f;
    // 보간하는 컴포넌트의 가장 긴 간격이다(프레임).
    ROCKS_PROPERTY(ScriptWritable) int32 interpolationMaxRate = 6;
    // 예산이 모자라도 보간하게 남겨 두는 칸의 최대 수다.
    ROCKS_PROPERTY(ScriptWritable) int32 maxInterpolatedComponents = 16;
    // 보간하는 컴포넌트 하나가 평균 계산 한 번의 얼마로 잡히는지다.
    ROCKS_PROPERTY(ScriptWritable) float interpolationCost = 0.75f;
    // 아직 재지 않은 컴포넌트의 비용으로 쓰는 시간이다.
    ROCKS_PROPERTY(ScriptWritable) float initialWorkUnitMs = 0.08f;
    // 화면 밖에서 계산하는 컴포넌트의 최대 수다.
    ROCKS_PROPERTY(ScriptWritable) int32 maxOffScreenComponents = 4;
    // 간격을 바꾼 뒤 다시 바꾸기까지 기다리는 프레임 수다(예산을 크게 넘을 때의 값).
    ROCKS_PROPERTY(ScriptWritable) int32 stateChangeFrames = 30;
    // 압박(필요한 계산의 수 / 할 수 있는 수)이 이 값보다 크면 일을 줄이기 시작한다.
    ROCKS_PROPERTY(ScriptWritable) float reducedWorkPressure = 1.5f;
    // 압박이 (기준 − 이 값)보다 작아져야 되돌린다. 두 기준(reducedWorkPressure,
    // emergencyPressure)의 절반을 넘지 못한다.
    ROCKS_PROPERTY(ScriptWritable) float reducedWorkHysteresis = 0.25f;
    // 압박이 새 값을 따라가는 빠르기다(1/초).
    ROCKS_PROPERTY(ScriptWritable) float pressureSmoothingSpeed = 3.0f;
    // 일을 줄이거나 되돌리는 사이의 프레임 수다. 압박이 클수록 최솟값에 가깝다.
    ROCKS_PROPERTY(ScriptWritable) int32 reducedWorkMinFrames = 2;
    ROCKS_PROPERTY(ScriptWritable) int32 reducedWorkMaxFrames = 20;
    // 압박이 이 값을 넘으면 더 많이, 더 자주 줄인다.
    ROCKS_PROPERTY(ScriptWritable) float aggressivePressure = 2.0f;
    // 한 번에 일을 줄이거나 되돌리는 컴포넌트의 최대 수다.
    ROCKS_PROPERTY(ScriptWritable) int32 reducedWorkMaxPerStep = 4;
    // 압박이 이 값 이상이면 allowReducedWork가 거짓인 컴포넌트의 일도 줄인다.
    ROCKS_PROPERTY(ScriptWritable) float emergencyPressure = 2.5f;
    // 거짓이면 아무리 모자라도 allowReducedWork가 거짓인 것은 줄이지 않는다.
    ROCKS_PROPERTY(ScriptWritable) bool allowEmergencyReduction = true;

    bool operator==(const AnimationBudgetParameters&) const noexcept = default;

    // 값마다 3.3절 표의 범위로 자른 설정이다. 유한하지 않은 값은 기본값이 된다.
    ROCKS_ANIMATIONBUDGET_API AnimationBudgetParameters Clamped() const noexcept;
};

} // namespace rocks
