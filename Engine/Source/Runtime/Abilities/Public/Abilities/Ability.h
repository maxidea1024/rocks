#pragma once

#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityActivationReasons.h>
#include <Abilities/AbilityCooldownTime.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityFailure.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AttributeComparison.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/TargetConfirm.h>
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Core/Traits.h>
#include <CurveAssets/CurveAsset.h>
#include <Gameplay/Components/MovementMode.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Tags/Tag.h>

namespace rocks {

class AbilityAttributeWait;
class AbilityConfirmWait;
class AbilityEffectRemovedWait;
class AbilityEffectSpecObject;
class AbilityEffectWait;
class AbilityEventWait;
class AbilityInputWait;
class AbilityMoveWait;
class AbilityMovementWait;
class AbilityRepeatWait;
class AbilityStateWait;
class AbilitySystemComponent;
class AbilityTagCountWait;
class AbilityTargetActor;
class AbilityTargets;
class AbilityTargetsWait;
class AbilityTask;
class AbilityTouchWait;
class AbilityUseWait;
class AbilityWait;
class Actor;
class PrimitiveComponent;
class World;
struct AbilityDefinitionTemplate;
struct AbilityScriptEffectQuery;
struct AbilityScriptEvent;
struct AbilityTargetFilter;

namespace detail {
class AbilityList;
struct AbilityInstance;
struct AbilityScriptWaits;
} // namespace detail

// 능력의 행동이다(UE UGameplayAbility — Docs/Design/Abilities 6.2절). 값은 AbilityDefinition에 있고
// 객체는 AbilitySystemComponent가 만들고 갖는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class ReloadAbility : public Ability {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit ReloadAbility(Allocator& allocator) noexcept : Ability(allocator) {}
//
//       // AbilityDefinition의 parameters에 적은 값이 들어온다.
//       ROCKS_PROPERTY(Edit, Category = "Reload") int32 rounds = 30;
//
//       bool CanActivate(const AbilityActivationContext&,
//                        AbilityActivationReasons& reasons) const noexcept override {
//           if (HasSpareAmmo(OwnerActor())) { return true; }
//           (void)reasons.Add(WeaponNoAmmo.Id());
//           return false;
//       }
//
//       void OnActivate(const AbilityActivationContext&) noexcept override {
//           // 비용을 내지 못하면 아무 일도 하지 않고 끝낸다.
//           if (Commit()) { Refill(OwnerActor(), rounds); }
//           (void)End();
//       }
//   };
//
// OnActivate가 돌아와도 능력은 끝나지 않는다. End나 Cancel을 불러야 끝난다. 이 객체의 함수 안에서
// 자신을 다시 시작시키면 그 함수가 끝난 뒤에 시작한다.
//
// 시간이나 이벤트를 기다리는 일은 AbilityTask로 한다(Abilities/AbilityTask.h). 능력이 쥐고, 능력이
// 끝나면 OnEnd를 부르기 전에 모두 끝낸다. 다른 GameplayTask도 이 객체를 주인으로 삼을 수 있다.
//
// 스레드: World의 게임 스레드 전용이다.
//
// Sparks 클래스가 파생하면 On 함수들의 기본 본문이 같은 일의 Receive 함수를 부른다(9.1절). C++
// 클래스가 On 함수를 재정의하고 기반을 부르지 않으면 그 클래스를 파생한 Sparks의 Receive 함수는
// 불리지 않는다.
//
// 사용 예(Sparks):
//   class Reload : Ability {
//       var Rounds: int32 = 30;
//
//       override fn ReceiveActivate() {
//           if (Commit()) { Refill(OwnerActor(), Rounds); }
//           End();
//       }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_ABILITIES_API Ability : public Object, public IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit Ability(Allocator& allocator) noexcept;
    ~Ability() noexcept;

    // --- 재정의 ---

    // 다른 조건이 모두 맞은 뒤 마지막으로 묻는다(UE CanActivateAbility). 거짓이면 시작하지 않는다.
    // 게임의 상태를 바꾸면 안 된다. 여기서 능력, 효과, 수치를 바꾸려 하면 Busy다. PerExecution이면
    // 시작할 객체가 아니라 묻는 데만 쓰는 객체가 받는다.
    virtual bool CanActivate(const AbilityActivationContext& context,
                             AbilityActivationReasons& reasons) const noexcept;

    // 비용과 재사용 대기의 적용 값을 만들 때마다 부른다(UE ApplyCost, ApplyCooldown).
    // CallerMagnitude의 값이나 레벨을 넣는다. PrepareCost는 시작할지 볼 때와 낼 때 모두 부르므로
    // 두 값이 어긋나지 않는다. PrepareCooldown은 낼 때만 부른다. 시작할 때는 대기의 태그만 보기
    // 때문이다. 게임의 상태를 바꾸면 안 된다. 부르는 객체는 볼 때는 CanActivate와, 낼 때는
    // Commit을 부른 것과 같다. 실패를 돌려주면 그 시작이나 Commit이 실패한다.
    //
    // 사용 예(효과 하나를 여러 능력이 나눠 쓰고 기간만 다르다):
    //   Result<void> PrepareCooldown(AbilityEffectSpec& cooldown) const noexcept override {
    //       return cooldown.SetCallerValue(cooldownSeconds.Id(), seconds);
    //   }
    virtual Result<void> PrepareCost(AbilityEffectSpec& cost) const noexcept;
    virtual Result<void> PrepareCooldown(AbilityEffectSpec& cooldown) const noexcept;

    // 효과로 적을 수 없는 비용이다. 탄약이나 소모품이 그렇다(UE CheckCost, ApplyCost). 앞의 것은
    // 시작할 때와 낼 때 cost의 효과를 본 바로 뒤에 묻는다. 거짓이면 시작이나 Commit이 Cost로
    // 실패한다. 게임의 상태를 바꾸면 안 된다. 뒤의 것은 cost의 효과를 낸 바로 뒤에 부른다. cost가
    // 비어 있어도 둘 다 부른다.
    //
    // 사용 예:
    //   bool CanPayExtraCost() const noexcept override { return Rounds(OwnerActor()) > 0; }
    //   void PayExtraCost() noexcept override { SpendRound(OwnerActor()); }
    virtual bool CanPayExtraCost() const noexcept;
    virtual void PayExtraCost() noexcept;

    // 시작했다(UE ActivateAbility). C++ 능력은 언제나 재정의한다. 기본 본문은 Sparks의 함수를
    // 부르고, 받을 함수가 없으면 Warning을 남기고 능력을 취소한다.
    virtual void OnActivate(const AbilityActivationContext& context) noexcept;

    // 끝났다(UE EndAbility). 어떻게 끝나든 OnActivate마다 한 번 온다. 능력이 건 태그와 막기는 아직
    // 그대로다.
    virtual void OnEnd(bool cancelled) noexcept;

    // 받았을 때와 뺄 때다(UE OnGiveAbility, OnRemoveAbility). PerExecution이면 묻는 데만 쓰는
    // 객체가 받는다.
    virtual void OnGranted() noexcept;
    virtual void OnRemoved() noexcept;

    // 몸 Actor가 바뀌었다(UE OnAvatarSet).
    virtual void OnAvatarSet() noexcept;

    // 도는 동안 자기 입력을 누르고 뗐다(UE InputPressed, InputReleased — 6.7절). OnActivate를
    // 부른 뒤부터 OnEnd 전까지만 온다. 입력으로 시작했는지는 상관없다. 콤보는 OnInputPressed에서
    // AbilitySystem()->TryActivate(GrantHandle())를 부른다. 이 함수가 끝난 뒤에 다시 시작한다.
    //
    // 사용 예(모았다가 떼면 쏜다):
    //   void OnInputReleased() noexcept override { Fire(); (void)End(); }
    virtual void OnInputPressed() noexcept;
    virtual void OnInputReleased() noexcept;

    // --- 능력이 부르는 함수 ---

    // 도는 것을 끝낸다. 돌고 있지 않으면 NotReady, CanActivate나 크기 계산 안이면 Busy다.
    Result<void> End() noexcept;

    // 도는 것을 취소로 끝낸다. 오류: SetCancelable(false)면 Unsupported, 나머지는 End와 같다.
    Result<void> Cancel() noexcept;

    // 거짓이면 도는 동안 취소되지 않는다. 능력을 빼거나 컴포넌트가 떠날 때는 그래도 끝난다. 시작할
    // 때마다 참으로 돌아간다. 오류는 End와 같다.
    Result<void> SetCancelable(bool cancelable) noexcept;

    // 거짓이면 도는 동안 blockAbilities를 풀어 둔다. 마무리 동작 가운데 다음 공격을 받아 줄 때
    // 쓴다. 시작할 때마다 참으로 돌아간다. 오류는 End의 것과 할당 실패다.
    Result<void> SetBlocking(bool blocking) noexcept;

    // 비용을 내고 재사용 대기를 건다(UE CommitAbility — 6.5절). 시작할 때 본 것을 다시 본다. 둘 다
    // 되거나 둘 다 안 된다. 거짓이면 아무것도 내지 않은 것이므로 능력을 끝낸다. OnActivate부터
    // OnEnd가 돌아올 때까지만 듣고, 그 밖과 CanActivate 안에서는 거짓이다. failure를 주면 까닭을
    // 적는다. 부를 수 없는 때이거나 할당 실패처럼 게임의 사정이 아니면 Rejected다. 되면
    // Committed를 알린다.
    //
    // 비용이나 대기를 들은 쪽이 이 능력을 끝냈을 수도 있다. 그때도 냈으면 참이다. PerExecution은 다
    // 내기 전에 끝나면 대기를 떼고 Cancelled다.
    [[nodiscard]] bool Commit(AbilityFailure* failure = nullptr) noexcept;

    // 하나만 보고 낸다. Committed를 알리지 않는다. 쏠 때 비용을 내고 끝날 때 대기를 거는 능력이
    // 쓴다. 나머지는 위와 같다.
    [[nodiscard]] bool CommitCost(AbilityFailure* failure = nullptr) noexcept;
    [[nodiscard]] bool CommitCooldown(AbilityFailure* failure = nullptr) noexcept;

    // AbilityDefinition의 effects에서 이름이 effect인 것을 쓸 값을 만든다(UE
    // MakeOutgoingGameplayEffectSpec). 레벨은 능력의 것이고, 문맥이 이 능력을 가리키고, 능력의
    // 태그를 원본의 태그로 더한다. 오류: 뺀 능력이면 NotReady, 없는 이름이면 NotFound, 할당 실패.
    Result<AbilityEffectSpec> MakeEffectSpec(Name effect) noexcept;

    // 이름이 effect인 것을 자신에게 적용한다. 오류는 MakeEffectSpec과
    // AbilitySystemComponent::ApplyEffect의 것이다.
    Result<AbilityEffectApplied> ApplyEffect(Name effect) noexcept;

    // target에 적용한다. Actor나 AbilitySystemComponent다. 오류: 능력 체계가 없는 대상이면
    // NotFound, 나머지는 위와 같다. 적용이 부른 게임 코드가 이 능력을 끝낼 수 있다. OnEnd에서 뗄
    // 효과면 돌아온 뒤 IsActive를 보고, 끝났으면 바로 뗀다.
    //
    // 사용 예:
    //   (void)ApplyEffectTo(hit.actor, burnName);
    Result<AbilityEffectApplied> ApplyEffectTo(ObjectHandle target, Name effect) noexcept;

    // data의 대상마다 적용한다. 반환과 attached는 AbilitySystemComponent::ApplyEffectToTargets의
    // 것이고, 오류는 그것과 MakeEffectSpec의 것이다. 적용이 부른 게임 코드가 이 능력을 끝내면 남은
    // 대상에는 적용하지 않고 그때까지의 수를 돌려준다. attached를 주었으면 끝나게 한 대상에 방금
    // 붙은 것도 떼고 세지 않는다. OnEnd가 뗄 수 없었기 때문이다. OnEnd에서 부르면 모두에게
    // 적용한다.
    //
    // 사용 예(이벤트에 실려 온 대상에 적용하고 끝날 때 떼려고 적어 둔다):
    //   if (context.event != nullptr && context.event->targetData.HasValue()) {
    //       (void)ApplyEffectToTargets(context.event->targetData.Value(), slowName, &slowed_);
    //   }
    //   ... OnEnd에서 slowed_의 것을 모두 떼고 비운다.
    Result<uint32> ApplyEffectToTargets(const AbilityTargetData& data, Name effect,
                                        Array<AbilityEffectHandle>* attached = nullptr) noexcept;

    // data에서 filter에 맞는 것만 담은 새 목록이다. 자신은 몸 Actor다. 오류: 뺀 능력이면 NotReady,
    // 나머지는 FilterAbilityTargets의 것이다.
    Result<AbilityTargetData> FilterTargets(const AbilityTargetData& data,
                                            const AbilityTargetFilter& filter) const noexcept;

    // type의 Actor를 at에 만든다(UE UAbilityTask_SpawnActor — 7.2절). 소유자는 OwnerActor, 원인은
    // AvatarActor다. prepare(ObjectHandle) → Result<void>는 만든 뒤 OnAwake 전에 부른다. 투사체의
    // 속도처럼 시작할 때 볼 값을 채우는 자리다. 실패를 돌려주면 그 Actor를 없앤다. 만든 Actor는
    // 능력이 끝나도 남는다. 없애기로 한 Actor는 소유자나 원인으로 넣지 않는다.
    //
    // 사용 예:
    //   auto shot = SpawnActor(ClassRef<Actor>::Of<Arrow>(), muzzle, [&](ObjectHandle arrow)
    //   noexcept {
    //       return world.With<Arrow>(arrow, [&](Arrow& value) noexcept { value.Load(damage); });
    //   });
    //
    // OnActivate부터 OnEnd가 돌아올 때까지만 듣고, 그 밖에는 NotReady다. 오류: 크기 계산 안이면
    // Busy, 권한이 없는 쪽이면 WrongContext, type이 비었거나 Actor가 아니면 InvalidArgument,
    // 등록되지 않은 클래스면 NotFound, prepare의 오류, World::SpawnActor의 오류. 만드는 동안 부른
    // 게임 코드가 이 능력을 끝낼 수 있다.
    template <class Call>
    Result<ObjectHandle> SpawnActor(ClassRef<Actor> type, const Transform& at,
                                    Call&& prepare) noexcept {
        using Target = RemoveReferenceT<Call>;
        return SpawnActorThrough(type, at, const_cast<void*>(static_cast<const void*>(&prepare)),
                                 [](void* target, ObjectHandle actor) noexcept -> Result<void> {
                                     return (*static_cast<Target*>(target))(actor);
                                 });
    }

    Result<ObjectHandle> SpawnActor(ClassRef<Actor> type, const Transform& at) noexcept {
        return SpawnActorThrough(type, at, nullptr, nullptr);
    }

    // 이름이 state인 상태(AbilityStateTask)를 모두 끝낸다(UE EndAbilityState). 상태의 함수가
    // Ended를 받는다. 반환: 끝낸 수다. 오류: 돌고 있지 않으면 NotReady, 빈 이름이면
    // InvalidArgument, 크기 계산 안이면 Busy, 상태의 함수가 서로를 너무 깊이 끝내면
    // CapacityExceeded.
    Result<uint32> EndState(Name state) noexcept;

    // 상태를 모두 끝낸다. 빈 이름이 없을 뿐 오류는 위와 같다.
    Result<uint32> EndAllStates() noexcept;

    // --- 조회 ---

    // 돌고 있는지다. OnEnd 안에서는 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsActive() const noexcept;

    // 자기 입력이 눌려 있는지다. 받기 전부터 누르고 있던 입력은 눌리지 않은 것이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsInputHeld() const noexcept;

    // 이 능력을 받은 컴포넌트다. 뺀 뒤나 끝난 PerExecution 객체면 null이다. 아래의 것들도 그때는
    // 비었다.
    AbilitySystemComponent* AbilitySystem() const noexcept;

    // 받은 능력의 handle이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityHandle GrantHandle() const noexcept;

    // 능력을 가진 Actor와 능력이 움직이는 몸 Actor다. 사라졌으면 null이다.
    ObjectHandle OwnerActor() const noexcept;
    ObjectHandle AvatarActor() const noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) float Level() const noexcept;

    // 능력을 준 물건이다(AbilityGrantOptions::sourceObject). 사라졌는지는 확인하지 않는다.
    ObjectHandle SourceObject() const noexcept;

    // 남은 재사용 대기다. 대기 중이 아니면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<AbilityCooldownTime> CooldownRemaining() const noexcept;

    // 능력의 데이터다.
    const AbilityDefinitionTemplate* Definition() const noexcept;

    // --- IGameplayTaskOwner ---

    // 이 능력이 쥔 task면 능력을 가진 컴포넌트고, 아니면 null이다.
    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override;
    ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept override;
    ObjectHandle GameplayTaskAvatarActor(const GameplayTask* task) const noexcept override;
    // 도는 능력이면 task를 쥔다. 돌고 있지 않으면 Error를 남기고, 그 task는 바로 끝난다.
    void OnGameplayTaskInitialized(GameplayTask& task) noexcept override;
    void OnGameplayTaskDeactivated(GameplayTask& task) noexcept override;

    // --- Sparks가 재정의하는 함수(9.1절) ---
    //
    // 위의 같은 일을 하는 가상 함수의 기본 본문이 부른다. C++는 위의 것을 재정의한다. 바로 돌아와야
    // 하므로 기다리는 일은 Launch로 시작한다. 답을 돌려주는 함수가 오류로 끝나면 거짓이나 실패로
    // 보고 능력 객체마다 한 번 Warning을 남긴다.

    // CanActivate다. 이벤트로 시작하면 둘을 차례로 묻는다(UE ShouldAbilityRespondToEvent). 거절하는
    // 까닭은 AddFailureReason으로 더한다. 여기서 기다리기를 시작하지 않는다. 답에 쓰이지 못하고
    // 능력이 끝날 때까지 남는다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveCanActivate() noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> ReceiveCanActivateFromEvent(const AbilityScriptEvent& eventData) noexcept;

    // OnActivate다. 이벤트로 시작했고 ReceiveActivateFromEvent를 재정의했으면 그것만 부른다. 오류로
    // 끝나면 SetCancelable과 상관없이 능력을 취소한다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveActivate() noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveActivateFromEvent(const AbilityScriptEvent& eventData) noexcept;

    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveEnd(bool cancelled) noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveGranted() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveRemoved() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveAvatarSet() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveInputPressed() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveInputReleased() noexcept;

    // spec은 부르는 동안만 값을 갖는다.
    //
    // 사용 예(Sparks):
    //   override fn ReceivePrepareCooldown(spec: AbilityEffectSpecObject?): Result<void> {
    //       _ = spec?.SetCallerValue(Tag("Data.Cooldown"), Seconds);
    //       return;
    //   }
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void> ReceivePrepareCost(WeakObjectRef<AbilityEffectSpecObject> spec) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<void>
    ReceivePrepareCooldown(WeakObjectRef<AbilityEffectSpecObject> spec) noexcept;

    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveCanPayExtraCost() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceivePayExtraCost() noexcept;

    // --- Sparks가 부르는 함수(9.1절) ---
    //
    // 위의 같은 이름의 것이다. 오류면 Warning을 남기고 거짓이나 빈 값이다. C++는 위의 것을 부른다.

    // 시작을 거절하는 까닭의 태그를 더한다. ReceiveCanActivate와 ReceiveCanActivateFromEvent
    // 안에서만 듣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddFailureReason")
    bool ScriptAddFailureReason(const tags::Tag& tag) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Commit") bool ScriptCommit() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CommitCost") bool ScriptCommitCost() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CommitCooldown")
    bool ScriptCommitCooldown() noexcept;

    // 이미 끝났으면 조용히 아무 일도 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "End") void ScriptEnd() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Cancel") void ScriptCancel() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetCancelable")
    void ScriptSetCancelable(bool cancelable) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetBlocking")
    void ScriptSetBlocking(bool blocking) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "MakeEffectSpec")
    WeakObjectRef<AbilityEffectSpecObject> ScriptMakeEffectSpec(StringView effect) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ApplyEffect")
    Optional<AbilityEffectApplied> ScriptApplyEffect(StringView effect) noexcept;
    // 능력 체계가 없는 대상이면 로그 없이 비었다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ApplyEffectTo")
    Optional<AbilityEffectApplied> ScriptApplyEffectTo(WeakObjectRef<Object> target,
                                                       StringView effect) noexcept;
    // 적용한 수다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ApplyEffectToTargets")
    int32 ScriptApplyEffectToTargets(WeakObjectRef<AbilityTargets> targets,
                                     StringView effect) noexcept;

    // 빈 대상 목록이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "MakeTargets")
    WeakObjectRef<AbilityTargets> ScriptMakeTargets() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "FilterTargets")
    WeakObjectRef<AbilityTargets> ScriptFilterTargets(WeakObjectRef<AbilityTargets> targets,
                                                      const AbilityTargetFilter& filter) noexcept;

    // Sparks에서는 클래스를 타입 인자로 준다. 필드나 parameters에 담은 클래스는 SpawnActorOf로
    // 준다.
    //
    // 사용 예(Sparks): let arrow = SpawnActor<Arrow>(at) ?? return;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SpawnActor")
    WeakObjectRef<Actor> ScriptSpawnActor(ClassRef<Actor> type, const Transform& at) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SpawnActorOf")
    WeakObjectRef<Actor> ScriptSpawnActorOf(const Transform& at, ClassRef<Actor> type) noexcept;

    // 끝낸 수다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "EndState")
    int32 ScriptEndState(StringView state) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "EndAllStates") int32 ScriptEndAllStates() noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilitySystem")
    WeakObjectRef<AbilitySystemComponent> ScriptAbilitySystem() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "OwnerActor")
    WeakObjectRef<Actor> ScriptOwnerActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AvatarActor")
    WeakObjectRef<Actor> ScriptAvatarActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "SourceObject")
    WeakObjectRef<Object> ScriptSourceObject() const noexcept;

    // --- Sparks가 기다리는 함수(9.5절) ---
    //
    // Abilities/Tasks의 task를 시작하고 그것을 듣는 객체를 준다. target이 null이면 능력을 가진
    // 쪽이고, once가 거짓이면 능력이 끝나거나 Cancel할 때까지 듣는다. 하지 못하면 Warning을 남기고
    // 취소로 끝난 객체다. C++는 task를 바로 쓴다.
    //
    // 사용 예(Sparks):
    //   override fn ReceiveActivate() { Launch(Charge()); }
    //
    //   async fn Charge() {
    //       await WaitDelay(0.5).Finished;
    //       Fire();
    //       End();
    //   }

    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitDelay")
    WeakObjectRef<AbilityWait> ScriptWaitDelay(double seconds) noexcept;
    // 첫 번은 바로다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "Repeat")
    WeakObjectRef<AbilityRepeatWait> ScriptRepeat(double interval, int32 count) noexcept;
    // exact가 거짓이면 하위 태그의 이벤트도 듣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEvent")
    WeakObjectRef<AbilityEventWait> ScriptWaitEvent(const tags::Tag& tag, bool exact,
                                                    WeakObjectRef<Object> target,
                                                    bool once) noexcept;

    // 이미 그러면 바로 이루어진다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTagAdded")
    WeakObjectRef<AbilityWait> ScriptWaitTagAdded(const tags::Tag& tag,
                                                  WeakObjectRef<Object> target, bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTagRemoved")
    WeakObjectRef<AbilityWait>
    ScriptWaitTagRemoved(const tags::Tag& tag, WeakObjectRef<Object> target, bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTagCount")
    WeakObjectRef<AbilityTagCountWait> ScriptWaitTagCount(const tags::Tag& tag,
                                                          WeakObjectRef<Object> target) noexcept;
    // required를 모두 가졌고 ignored를 하나도 갖지 않은 것이 맞는 것이다. 한쪽은 비어도 된다. 이미
    // 그러면 바로 이루어진다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTagsMatch")
    WeakObjectRef<AbilityWait> ScriptWaitTagsMatch(const tags::TagSet& required,
                                                   const tags::TagSet& ignored,
                                                   WeakObjectRef<Object> target,
                                                   bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTagsFail")
    WeakObjectRef<AbilityWait> ScriptWaitTagsFail(const tags::TagSet& required,
                                                  const tags::TagSet& ignored,
                                                  WeakObjectRef<Object> target, bool once) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAttributeChange")
    WeakObjectRef<AbilityAttributeWait> ScriptWaitAttributeChange(const AttributeRef& attribute,
                                                                  WeakObjectRef<Object> target,
                                                                  bool once) noexcept;
    // 이미 그러면 바로 이루어진다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAttribute")
    WeakObjectRef<AbilityWait> ScriptWaitAttribute(const AttributeRef& attribute,
                                                   AttributeComparison until, float value,
                                                   WeakObjectRef<Object> target,
                                                   bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAttributeRatio")
    WeakObjectRef<AbilityWait> ScriptWaitAttributeRatio(const AttributeRef& numerator,
                                                        const AttributeRef& denominator,
                                                        AttributeComparison until, float ratio,
                                                        WeakObjectRef<Object> target,
                                                        bool once) noexcept;

    // target이 받은 효과다. periodic이면 주기마다 실행되는 것도 듣는다. 모든
    // 효과를 들으려면 query의 MatchAll을 켠다. 빈 질의는 잘못이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEffectReceived")
    WeakObjectRef<AbilityEffectWait> ScriptWaitEffectReceived(const AbilityScriptEffectQuery& query,
                                                              bool periodic,
                                                              WeakObjectRef<Object> target,
                                                              bool once) noexcept;
    // target이 건 효과다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEffectGiven")
    WeakObjectRef<AbilityEffectWait> ScriptWaitEffectGiven(const AbilityScriptEffectQuery& query,
                                                           bool periodic,
                                                           WeakObjectRef<Object> target,
                                                           bool once) noexcept;
    // target의 면역이 막은 효과다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEffectBlocked")
    WeakObjectRef<AbilityEffectWait> ScriptWaitEffectBlocked(const AbilityScriptEffectQuery& query,
                                                             WeakObjectRef<Object> target,
                                                             bool once) noexcept;
    // 쌓인 수가 바뀔 때마다 듣는다. 효과가 사라지면 끝난다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEffectStacks")
    WeakObjectRef<AbilityEffectWait>
    ScriptWaitEffectStacks(const AbilityEffectHandle& effect) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitEffectRemoved")
    WeakObjectRef<AbilityEffectRemovedWait>
    ScriptWaitEffectRemoved(const AbilityEffectHandle& effect) noexcept;

    // with를 가졌고 without을 갖지 않은 능력이다. 빈 태그는 묻지 않는다. includeTriggered면
    // 이벤트나 태그로 시작한 능력도 듣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAbilityStarted")
    WeakObjectRef<AbilityUseWait>
    ScriptWaitAbilityStarted(const tags::Tag& with, const tags::Tag& without, bool includeTriggered,
                             WeakObjectRef<Object> target, bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAbilityCommitted")
    WeakObjectRef<AbilityUseWait> ScriptWaitAbilityCommitted(const tags::Tag& with,
                                                             const tags::Tag& without,
                                                             WeakObjectRef<Object> target,
                                                             bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitAbilityEnded")
    WeakObjectRef<AbilityUseWait> ScriptWaitAbilityEnded(const tags::Tag& with,
                                                         const tags::Tag& without,
                                                         WeakObjectRef<Object> target,
                                                         bool once) noexcept;

    // 능력 자신의 입력이다. Press는 새로 누르기를, Held와 Release는 그런 상태를 기다린다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitInputPress")
    WeakObjectRef<AbilityInputWait> ScriptWaitInputPress() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitInputHeld")
    WeakObjectRef<AbilityInputWait> ScriptWaitInputHeld() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitInputRelease")
    WeakObjectRef<AbilityInputWait> ScriptWaitInputRelease() noexcept;
    // 플레이어의 확인이나 취소다. WaitCancel은 취소만 듣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitConfirm")
    WeakObjectRef<AbilityConfirmWait> ScriptWaitConfirm() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitCancel")
    WeakObjectRef<AbilityConfirmWait> ScriptWaitCancel() noexcept;
    // 이름 붙은 상태를 시작한다. EndState나 능력의 끝이 끝낸다. endCurrent면 앞의 상태를 모두
    // 끝내고 시작한다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "StartState")
    WeakObjectRef<AbilityStateWait> ScriptStartState(StringView state, bool endCurrent) noexcept;

    // component가 null이면 몸 Actor의 몸통이다. filter에 맞는 상대만 듣는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitOverlapBegin")
    WeakObjectRef<AbilityTouchWait>
    ScriptWaitOverlapBegin(WeakObjectRef<PrimitiveComponent> component,
                           const AbilityTargetFilter& filter, bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitOverlapEnd")
    WeakObjectRef<AbilityTouchWait>
    ScriptWaitOverlapEnd(WeakObjectRef<PrimitiveComponent> component,
                         const AbilityTargetFilter& filter, bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitHit")
    WeakObjectRef<AbilityTouchWait> ScriptWaitHit(WeakObjectRef<PrimitiveComponent> component,
                                                  const AbilityTargetFilter& filter,
                                                  bool once) noexcept;
    // 이동 모드가 mode가 된 것을 듣는다. 이미 그래도 다시 그렇게 될 때까지 기다린다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitMovementMode")
    WeakObjectRef<AbilityMovementWait> ScriptWaitMovementMode(MovementMode mode,
                                                              bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitMovementModeChange")
    WeakObjectRef<AbilityMovementWait> ScriptWaitMovementModeChange(bool once) noexcept;
    // direction 쪽 속도가 minimumSpeed(cm/s)를 넘기를 기다린다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitVelocity")
    WeakObjectRef<AbilityWait> ScriptWaitVelocity(const Vec3d& direction, double minimumSpeed,
                                                  bool once) noexcept;
    // 몸 Actor를 옮긴다. curve는 시간의 비를 옮긴 비로 바꾼다. 실수 커브면 세 축에 같이, 벡터
    // 커브면 축마다 쓰고, null이면 고르게 옮긴다. 읽어 둔 커브여야 한다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "MoveToLocation")
    WeakObjectRef<AbilityMoveWait>
    ScriptMoveToLocation(const Vec3d& location, double seconds,
                         const SoftObjectRef<CurveAsset>& curve) noexcept;

    // type의 조준 Actor를 만들어 대상을 고르게 한다. 끝나면 그 Actor를 없앤다. seconds는 조준할 수
    // 있는 시간(초)이고 0이면 정하지 않는다. once가 거짓이면 고를 때마다 듣는다. Sparks에서는
    // 클래스를 타입 인자로 준다. 필드나 parameters에 담은 클래스는 WaitTargetsOf로 준다.
    //
    // 사용 예(Sparks): let aim = WaitTargets<FarAim>(TargetConfirm.Ask, 5.0, true);
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTargets")
    WeakObjectRef<AbilityTargetsWait> ScriptWaitTargets(ClassRef<AbilityTargetActor> type,
                                                        TargetConfirm confirm, double seconds,
                                                        bool once) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTargetsOf")
    WeakObjectRef<AbilityTargetsWait> ScriptWaitTargetsOf(TargetConfirm confirm,
                                                          ClassRef<AbilityTargetActor> type,
                                                          double seconds, bool once) noexcept;
    // 이미 있는 조준 Actor로 고르게 한다. 끝나도 없애지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptNonNull, ScriptName = "WaitTargetsWith")
    WeakObjectRef<AbilityTargetsWait> ScriptWaitTargetsWith(WeakObjectRef<AbilityTargetActor> actor,
                                                            TargetConfirm confirm, double seconds,
                                                            bool once) noexcept;

private:
    friend class detail::AbilityList;
    friend struct detail::AbilityScriptWaits;
    friend class AbilityTask;

    using PrepareActor = Result<void> (*)(void* target, ObjectHandle actor) noexcept;

    Result<ObjectHandle> SpawnActorThrough(ClassRef<Actor> type, const Transform& at, void* target,
                                           PrepareActor prepare) noexcept;

    // World가 아는 이름이다. 없으면 비었다.
    Name FindScriptName(StringView text) const noexcept;

    // 컴포넌트가 이 객체를 갖는 동안만 있다.
    ROCKS_NATIVE() detail::AbilityInstance* instance_ = nullptr;
    // 컴포넌트가 이 객체를 놓은 뒤에도 남는다.
    ROCKS_NATIVE() World* world_ = nullptr;
};

} // namespace rocks
