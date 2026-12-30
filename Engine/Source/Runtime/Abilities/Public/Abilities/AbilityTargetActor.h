#pragma once

#include <Abilities/AbilityTargetFilter.h>
#include <Abilities/AbilityTargetSource.h>
#include <Abilities/TargetReticle.h>
#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

class Ability;
class AbilitySystemComponent;
class AbilityTargetData;
class WaitTargetsTask;

// 조준하는 동안 World에 있으면서 대상을 고르는 Actor다(UE AGameplayAbilityTargetActor —
// Docs/Design/Abilities 7.4절). WaitTargetsTask가 만들고 없앤다. 조준하는 쪽에만 있고 복제하지
// 않는다. 엔진이 주는 것은 TargetTraceActor와 TargetRadiusActor다.
//
// 사용 예(가장 다친 아군 하나를 고르는 게임의 Actor):
//   ROCKS_CLASS()
//   class WoundedAllyTarget : public AbilityTargetActor {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit WoundedAllyTarget(Allocator& allocator) noexcept : AbilityTargetActor(allocator)
//       {}
//   protected:
//       void OnAim() noexcept override { ally_ = MostWounded(SourceTransform().Location()); }
//       bool CanConfirm() const noexcept override { return !ally_.IsNull(); }
//       ObjectHandle AimActor() const noexcept override { return ally_; }   // 이것을 고른다
//   private:
//       ROCKS_NATIVE() ObjectHandle ally_{};
//   };
//
// 사용 예(Sparks로 만든 같은 것):
//   class WoundedAllyTarget : AbilityTargetActor {
//       override fn ReceiveAim(): Actor? { return MostWounded(); }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API AbilityTargetActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTargetActor(Allocator& allocator) noexcept;
    ~AbilityTargetActor() noexcept;

    // 이 Actor로 조준하는 중인지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsTargeting() const noexcept {
        return task_ != nullptr;
    }

    // 조준하는 능력(Ability)과 그것을 가진 AbilitySystemComponent, 능력의 몸 Actor다. 조준하지 않을
    // 때는 null이다.
    ObjectHandle TargetingAbility() const noexcept;
    ObjectHandle TargetingSystem() const noexcept;
    ObjectHandle Avatar() const noexcept;

    // 조준하는 동안 둔 가늠쇠다. 없으면 null이다.
    ObjectHandle Reticle() const noexcept {
        return reticle_;
    }

    // 지금 대상을 고른다. TargetConfirm::Never면 이것만 고른다. 조준하지 않거나, CanConfirm이
    // 거짓이거나, 대상을 넘기는 가운데거나, 수치의 계산 안이면 아무 일도 없다. 부른 뒤에는 조준이
    // 끝났을 수 있다.
    ROCKS_FUNCTION(ScriptCallable) void SubmitTargets() noexcept;

    // 조준을 그만둔다. 수치의 계산 안이면 아무 일도 없다.
    ROCKS_FUNCTION(ScriptCallable) void CancelTargets() noexcept;

    // --- Sparks가 재정의하는 함수(9.5절) ---

    // 겨눌 Actor를 찾는다. OnAim의 기본 본문이 부르므로 엔진의 조준 Actor를 파생한 것에는 오지
    // 않는다. 거르기를 지나지 못하면 null을 돌려준 것과 같다.
    ROCKS_FUNCTION(ScriptOverridable) virtual WeakObjectRef<Actor> ReceiveAim() noexcept;
    // AcceptsTarget이다. 오류로 끝나면 거절로 보고 조준마다 한 번 Warning을 남긴다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> ReceiveAcceptsTarget(WeakObjectRef<Actor> actor) const noexcept;
    // CanConfirm이다. 엔진의 조건을 지난 다음에 묻는다. 한 프레임에 여러 번 올 수 있다. 오류는
    // 위와 같다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveCanConfirm() const noexcept;

    // --- Sparks가 부르는 함수(9.5절) ---

    // source를 정한다. object는 Actor나 SceneComponent이고 null이면 몸 Actor다. 하지 못하면
    // Warning을 남기고 그대로 둔다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetSource")
    void ScriptSetSource(WeakObjectRef<Object> object, StringView socket,
                         const Vec3d& offset) noexcept;
    // reticleClass를 정한다. Sparks에서는 클래스를 타입 인자로 준다.
    //
    // 사용 예(Sparks): UseReticleClass<Marker>();
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UseReticleClass")
    void ScriptUseReticleClass(ClassRef<TargetReticle> type) noexcept {
        reticleClass = type;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "TargetingAbility")
    WeakObjectRef<Ability> ScriptTargetingAbility() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "TargetingSystem")
    WeakObjectRef<AbilitySystemComponent> ScriptTargetingSystem() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Avatar")
    WeakObjectRef<Actor> ScriptAvatar() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Reticle")
    WeakObjectRef<TargetReticle> ScriptReticle() const noexcept;

    // --- 값 ---

    ROCKS_PROPERTY(Edit, Category = "Targeting") AbilityTargetSource source;
    // 고를 Actor다. 엔진의 조준 Actor는 한 Actor를 한 번만 고르므로 unique는 쓰이지 않는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Targeting") AbilityTargetFilter filter;
    // 겨누는 자리에 둘 가늠쇠다. 비면 두지 않는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Reticle") ClassRef<TargetReticle> reticleClass;
    // 가늠쇠의 크기다. 폭발의 반지름을 보이는 데 쓴다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Reticle") Vec3d reticleScale = Vec3d::One();
    // 찾은 것을 프레임마다 그린다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Debug") bool debugDraw = false;

protected:
    // --- 재정의 ---

    // 값이 조준할 수 있는 것인지다. 조준하기 전에 부른다. 재정의는 기반을 부른다. 오류를
    // WaitTargetsTask::Start가 돌려준다.
    virtual Result<void> CheckSettings() const noexcept;

    // 조준이 시작했다. 곧이어 OnAim을 부른다.
    virtual void OnStartTargeting() noexcept;

    // 조준이 끝났다. 시작했으면 반드시 온다. 이 Actor가 사라질 때도 그렇다. 능력에 답하기 전이다.
    virtual void OnStopTargeting() noexcept;

    // 겨누는 것을 새로 찾는다. 시작할 때, 프레임마다 카메라를 움직인 뒤, 고르기 직전에 부른다.
    // 기본은 ReceiveAim이 준 것이다.
    virtual void OnAim() noexcept;

    // 지금 골라도 되는지다. 거짓이면 확인을 듣고도 조준을 이어 간다. OnAim 뒤에 부른다. 기본은
    // ReceiveCanConfirm에 묻는다.
    virtual bool CanConfirm() const noexcept;

    // 가늠쇠를 둘 자리다. OnAim 뒤에 부른다. 기본은 AimActor의 자리이고, 없으면
    // 몸 Actor의 자리다.
    virtual Vec3d AimLocation() const noexcept;

    // 겨누는 Actor다. OnAim 뒤에 부른다. 기본은 OnAim의 기본 본문이 찾은 것이다.
    virtual ObjectHandle AimActor() const noexcept;

    // 고른 것을 targets에 넣는다. OnAim과 CanConfirm 뒤에 부른다. 하나도 넣지 않아도 된다. 실패를
    // 돌려주면 Error를 남기고 조준을 취소한다. 기본은 AimActor를 넣는다.
    virtual Result<void> CollectTargets(AbilityTargetData& targets) noexcept;

    // 게임의 조건이다. filter에 맞는 것만 묻는다. actor는 Actor가 없는 맞은 자리면 null이다. 기본은
    // ReceiveAcceptsTarget에 묻는다.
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

    // 만들 때 몸 Actor의 자리에 놓이고 움직이지 않는다. 파생이 보여 줄 것을 붙인다.
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;

private:
    friend class WaitTargetsTask;

    // --- WaitTargetsTask가 부르는 함수 ---

    void StartTargeting(WaitTargetsTask& task) noexcept;
    void StopTargeting() noexcept;
    // 겨누는 것을 새로 찾고 targets에 넣는다. 반환: 골랐는지다. 오류는 CollectTargets의 것이다.
    Result<bool> Choose(AbilityTargetData& targets) noexcept;

    // OnAim을 부르고 가늠쇠를 옮긴다. 부른 뒤에는 조준이 끝났을 수 있다.
    void UpdateAim() noexcept;
    void SpawnReticle(const WaitTargetsTask& task) noexcept;
    // 가늠쇠를 겨눈 자리로 옮긴다. 조준이 끝났거나 가늠쇠가 없으면 아무 일도 없다.
    void PlaceReticle() noexcept;

    // 재정의한 Sparks 함수에 묻는다. 재정의하지 않았으면 참이다.
    template <class Ask>
    bool AskScript(const Guid& function, StringView name, const Ask& ask) const noexcept;

    // 조준하는 task다. 끝나며 지운다.
    ROCKS_NATIVE() WaitTargetsTask* task_ = nullptr;
    // 없는 socket을 알렸다.
    ROCKS_NATIVE() bool socketReported_ = false;
    ROCKS_NATIVE() ObjectHandle reticle_ {};
    // OnAim의 기본 본문이 찾은 것이다.
    ROCKS_NATIVE() ObjectHandle aimed_ {};
    // Sparks에 묻는 함수의 ID다. 조준을 시작할 때 찾는다.
    ROCKS_NATIVE() Guid acceptsTargetId_ {};
    ROCKS_NATIVE() Guid canConfirmId_ {};
    // Sparks가 답하지 못한 것을 알렸다.
    ROCKS_NATIVE() mutable bool scriptReported_ = false;
};

} // namespace rocks
