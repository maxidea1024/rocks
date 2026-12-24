#pragma once

#include <Abilities/AbilityTargetData.h>
#include <Abilities/Script/AbilityTargetChoice.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Abilities/TargetAnswer.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilityTargetActor;

namespace detail {

// 아직 꺼내지 않은 답 하나다. Chosen이면 targets가 있다.
struct AbilityTargetsHeard {
    TargetAnswer answer = TargetAnswer::Cancelled;
    Optional<AbilityTargetData> targets{};
};

} // namespace detail

// Ability의 WaitTargets와 WaitTargetsWith가 주는 기다리기다(Docs/Design/Abilities 9.5절). 취소와
// 시간이 지난 것도 답이다. WasCancelled는 답을 듣지 못한 것이다.
//
// 사용 예(Sparks — 바라보는 적에게 피해를 준다):
//   let aim = WaitTargets<FarAim>(TargetConfirm.Ask, 5.0, true);
//   await aim.Finished;
//   if (let targets = aim?.Targets()) { _ = ApplyEffectToTargets(targets, "Damage"); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityTargetsWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTargetsWait(Allocator& allocator) noexcept;
    ~AbilityTargetsWait() noexcept;

    // 마지막 답이다. 없으면 Cancelled다.
    ROCKS_FUNCTION(ScriptCallable, Pure) TargetAnswer Answer() const noexcept;

    // 마지막 답이 고른 대상이다. Chosen이 아니면 null이다. 부를 때마다 새로 만든다. 한 번 듣는
    // 기다리기면 능력의 이번 시작이 끝날 때까지, 계속 듣는 것이면 다음 스크립트 단계까지 산다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AbilityTargets> Targets() const noexcept;

    // 지난번에 꺼낸 뒤의 답이다.
    ROCKS_FUNCTION(ScriptCallable) Array<AbilityTargetChoice> TakeTargets() noexcept;

    // 조준하는 동안의 조준 Actor다. 끝났으면 null이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<AbilityTargetActor> TargetActor() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    // heard가 고른 대상의 객체다. 오류: 할당 실패.
    Result<WeakObjectRef<AbilityTargets>>
    MakeTargets(const detail::AbilityTargetsHeard& heard) const noexcept;

    ROCKS_NATIVE() detail::AbilityWaitResults<detail::AbilityTargetsHeard> results_;
};

} // namespace rocks
