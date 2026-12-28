#pragma once

#include <AnimationBudget/AnimationBudgetParameters.h>
#include <AnimationBudget/AnimationBudgetStats.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

// Sparks가 World의 애니메이션 예산을 켜고 정하는 객체다(Docs/Design/AnimationBudget 3.4절). 함수는
// AnimationBudgetSubsystem의 것과 같다. 배분기가 없는 World(전용 서버)에서는 아무 일도 하지 않는다.
//
// 사용 예(Sparks):
//   let budget = World.System<AnimationBudgetSystem>();
//   budget.SetEnabled(true);
ROCKS_CLASS(ScriptType)
class ROCKS_ANIMATIONBUDGET_API AnimationBudgetSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit AnimationBudgetSystem(Allocator& allocator) noexcept;

    ROCKS_FUNCTION(ScriptCallable) void SetEnabled(bool enabled) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsEnabled() const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetParameters(const AnimationBudgetParameters& parameters) const noexcept;
    ROCKS_FUNCTION(ScriptCallable) void ResetParameters() const noexcept;
    // 오류: 유한하지 않거나 음수면 InvalidArgument.
    ROCKS_FUNCTION(ScriptCallable) Result<void> AddExternalTime(float milliseconds) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) AnimationBudgetStats Stats() const noexcept;
};

} // namespace rocks
