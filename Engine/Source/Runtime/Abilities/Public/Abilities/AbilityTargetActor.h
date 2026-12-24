#pragma once

#include <Abilities/AbilityTargetFilter.h>
#include <Abilities/AbilityTargetSource.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <World/Actor.h>

namespace rocks {

class AbilityTargetData;
class WaitTargetsTask;

// 조준하는 동안 World에 있으면서 대상을 고르는 Actor다(UE AGameplayAbilityTargetActor —
// Docs/Design/Abilities 7.4절). WaitTargetsTask가 만들고 없앤다. 조준하는 쪽에만 있고 복제하지
// 않는다. 엔진이 주는 것은 TargetTraceActor와 TargetRadiusActor다.
//
// 사용 예(가장 다친 아군 하나를 고르는 게임의 Actor):
//   ROCKS_CLASS()
//   class WoundedAllyTarget final : public AbilityTargetActor {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit WoundedAllyTarget(Allocator& allocator) noexcept : AbilityTargetActor(allocator)
//       {}
//   protected:
//       void OnAim() noexcept override { ally_ = MostWounded(SourceTransform().Location()); }
//       bool CanConfirm() const noexcept override { return !ally_.IsNull(); }
//       Result<void> CollectTargets(AbilityTargetData& targets) noexcept override {
//           return targets.AddActors(Span<const ObjectHandle>(&ally_, 1));
//       }
//   private:
//       ROCKS_NATIVE() ObjectHandle ally_{};
//   };
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API AbilityTargetActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTargetActor(Allocator& allocator) noexcept;
    ~AbilityTargetActor() noexcept;

    // 이 Actor로 조준하는 중인지다.
    bool IsTargeting() const noexcept {
        return task_ != nullptr;
    }

    // 조준하는 능력(Ability)과 그것을 가진 AbilitySystemComponent, 능력의 몸 Actor다. 조준하지 않을
    // 때는 null이다.
    ObjectHandle TargetingAbility() const noexcept;
    ObjectHandle TargetingSystem() const noexcept;
    ObjectHandle Avatar() const noexcept;

    // 지금 대상을 고른다. TargetConfirm::Never면 이것만 고른다. 조준하지 않거나, CanConfirm이
    // 거짓이거나, 대상을 넘기는 가운데면 아무 일도 없다. 부른 뒤에는 조준이 끝났을 수 있다.
    void SubmitTargets() noexcept;

    // 조준을 그만둔다.
    void CancelTargets() noexcept;

    // --- 값 ---

    ROCKS_PROPERTY(Edit, Category = "Targeting") AbilityTargetSource source;
    // 고를 Actor다. 엔진의 조준 Actor는 한 Actor를 한 번만 고르므로 unique는 쓰이지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Targeting") AbilityTargetFilter filter;
    // 찾은 것을 프레임마다 그린다.
    ROCKS_PROPERTY(Edit, Category = "Debug") bool debugDraw = false;

protected:
    // --- 재정의 ---

    // 조준이 시작했다. 곧이어 OnAim을 부른다.
    virtual void OnStartTargeting() noexcept;

    // 조준이 끝났다. 시작했으면 반드시 온다. 이 Actor가 사라질 때도 그렇다. 능력에 답하기 전이다.
    virtual void OnStopTargeting() noexcept;

    // 겨누는 것을 새로 찾는다. 시작할 때, 프레임마다 카메라를 움직인 뒤, 고르기 직전에 부른다.
    virtual void OnAim() noexcept;

    // 지금 골라도 되는지다. 거짓이면 확인을 듣고도 조준을 이어 간다. OnAim 뒤에 부른다.
    virtual bool CanConfirm() const noexcept;

    // 고른 것을 targets에 넣는다. OnAim과 CanConfirm 뒤에 부른다. 하나도 넣지 않아도 된다. 실패를
    // 돌려주면 Error를 남기고 조준을 취소한다.
    virtual Result<void> CollectTargets(AbilityTargetData& targets) noexcept = 0;

    // 게임의 조건이다. filter에 맞는 것만 묻는다. actor는 Actor가 없는 맞은 자리면 null이다.
    //
    // 사용 예(적만 고른다):
    //   return IsHostile(Avatar(), actor);
    virtual bool AcceptsTarget(ObjectHandle actor) const noexcept;

    // --- 파생이 부르는 함수 ---

    // actor가 filter와 AcceptsTarget을 모두 지나는지다. 떠나기로 한 Actor는 지나지 못한다.
    bool Passes(ObjectHandle actor) const noexcept;

    // source의 자리다. 없는 socket이면 Warning을 조준마다 한 번 남기고 object의 자리를 쓴다.
    // object가 사라졌으면 몸 Actor의 자리다.
    Transform SourceTransform() noexcept;

    // source의 object가 든 Actor다. 추적이 스스로를 맞지 않게 할 때 쓴다.
    ObjectHandle SourceActor() const noexcept;

    // 재정의는 기반을 부른다.
    void OnLateTick(const TickContext& context) noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

private:
    friend class WaitTargetsTask;

    // --- WaitTargetsTask가 부르는 함수 ---

    Result<void> CheckFilter() const noexcept;
    void StartTargeting(WaitTargetsTask& task) noexcept;
    void StopTargeting() noexcept;
    // 겨누는 것을 새로 찾고 targets에 넣는다. 반환: 골랐는지다. 오류는 CollectTargets의 것이다.
    Result<bool> Choose(AbilityTargetData& targets) noexcept;

    // 조준하는 task다. 끝나며 지운다.
    ROCKS_NATIVE() WaitTargetsTask* task_ = nullptr;
    // 없는 socket을 알렸다.
    ROCKS_NATIVE() bool socketReported_ = false;
};

} // namespace rocks
