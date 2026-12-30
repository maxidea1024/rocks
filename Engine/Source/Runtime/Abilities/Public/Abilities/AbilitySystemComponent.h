#pragma once

#include <Abilities/Ability.h>
#include <Abilities/AbilityActivation.h>
#include <Abilities/AbilityCooldownTime.h>
#include <Abilities/AbilityCueHandle.h>
#include <Abilities/AbilityCueParameters.h>
#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityDefinitionTemplate.h>
#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityGrantOptions.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityInputMap.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilityKitOptions.h>
#include <Abilities/AbilityRemoval.h>
#include <Abilities/AbilityTargetData.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/AttributeChange.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/AttributeSet.h>
#include <Abilities/AttributeSetEntry.h>
#include <Abilities/AttributeValue.h>
#include <Abilities/IAbilitySystemOwner.h>
#include <Abilities/Save/AbilityRestoreReport.h>
#include <Abilities/Save/AbilitySaveOptions.h>
#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Abilities/Script/AbilityEffectNotice.h>
#include <Abilities/Script/AbilityEffectSpecObject.h>
#include <Abilities/Script/AbilityEventWatch.h>
#include <Abilities/Script/AbilityPreload.h>
#include <Abilities/Script/AbilityRestore.h>
#include <Abilities/Script/AbilityScriptCue.h>
#include <Abilities/Script/AbilityScriptEffectQuery.h>
#include <Abilities/Script/AbilityScriptEvent.h>
#include <Abilities/Script/AbilityScriptGrant.h>
#include <Abilities/Script/AbilityStateData.h>
#include <Abilities/Script/AttributeWatch.h>
#include <Abilities/Script/TagWatch.h>
#include <Abilities/StartingAbility.h>
#include <Abilities/StartingEffect.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagEffectTable.h>
#include <Abilities/TagWatchKind.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Event.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Tags/ITagOwner.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

class InputComponent;
struct AbilityEventData;

namespace detail {
class AbilityList;
class AbilitySystemState;
struct AbilityGrant;
struct AbilitySystemAccess;
struct ActiveEffect;
struct GivenKit;
} // namespace detail

// Actor의 능력 체계다(UE UAbilitySystemComponent — Docs/Design/Abilities 2장). 수치 묶음과 태그의
// 수를 갖고, 바뀌면 알린다. 플레이어의 능력은 보통 PlayerState에 붙인다. 그러면 Pawn이 바뀌어도
// 남는다. 다른 Actor의 컴포넌트는 FindAbilitySystem으로 찾는다.
//
// 사용 예:
//   auto made = world.AddComponent<AbilitySystemComponent>(actor);
//   (void)world.With<AbilitySystemComponent>(made.Value(), [&](AbilitySystemComponent& abilities)
//       noexcept {
//       (void)abilities.AddAttributeSet<HealthSet>();
//       (void)abilities.ApplyToAttribute(health, AttributeOp::Add, -25.0f);
//       return abilities.Attribute(health)->currentValue;   // 75
//   });
//
// 수명: 묶음은 컴포넌트가 깨어날 때 생기고 World를 떠날 때 사라진다. 태그는 등록된 뒤부터 걸 수
// 있다. 편집 World에서는 묶음을 만들지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, DisplayName = "Ability System", Category = "Abilities")
class ROCKS_ABILITIES_API AbilitySystemComponent : public GameplayTasksComponent,
                                                   public tags::ITagOwner,
                                                   public IAbilitySystemOwner {
    ROCKS_GENERATED_BODY()

public:
    using AttributeWatcher = Function<void(const AttributeChange&)>;
    using TagWatcher = Function<void(const TagCountChange&)>;
    using EffectWatcher = Function<void(const AbilityEffectEvent&)>;
    using AbilityWatcher = Function<void(const AbilityEvent&)>;
    using EventWatcher = Function<void(const AbilityEventData&)>;

    // RemoveEffect가 쌓인 것을 모두 빼는 수다.
    static constexpr uint32 AllStacks = NumericLimits<uint32>::Max();

    explicit AbilitySystemComponent(Allocator& allocator) noexcept;
    ~AbilitySystemComponent() noexcept override;

    // --- Actor ---

    // 능력을 가진 Actor와 능력이 움직이는 몸 Actor를 정한다(UE InitAbilityActorInfo). 부르지
    // 않으면 둘 다 이 컴포넌트의 Actor다. null이면 그 자리는 이 컴포넌트의 Actor다. 몸 Actor가
    // 바뀌면 받은 능력의 OnAvatarSet을 부르고, 스스로 시작하는 능력의 시작을 시도한다. 도는 능력은
    // 그대로 둔다. 오류: 계산이나 Ability::CanActivate 안이면 Busy(그대로).
    //
    // 사용 예(PlayerState가 가진 능력을 새 Pawn에 잇는다):
    //   (void)abilities.SetActors(playerState, pawn);
    Result<void> SetActors(ObjectHandle owner, ObjectHandle avatar) noexcept;

    // 능력을 가진 Actor다. 사라졌으면 null이다.
    ObjectHandle OwnerActor() const noexcept;

    // 능력이 움직이는 Actor다. 사라졌으면 null이다. 다른 Actor로 바꿔 답하지 않는다.
    ObjectHandle AvatarActor() const noexcept;

    // --- 수치 묶음 ---

    // 깨어날 때 만드는 묶음이다.
    const Array<AttributeSetEntry>& AttributeSets() const noexcept {
        return attributeSets_;
    }

    // 묶음을 만들어 붙인다. 살아 있는 효과가 이 묶음의 수치를 바꾸고 있었으면 바로 듣는다. 반환: 새
    // 묶음 객체. 오류: World에 등록되기 전이면 NotReady, AttributeSet의 파생이 아니거나 추상
    // 클래스면 InvalidArgument, 등록되지 않은 클래스면 NotFound, 같은 클래스나 그 기반·파생이 이미
    // 있거나 같은 수치를 가진 묶음이 있으면 AlreadyExists, 묶음의 hook 안이면 Busy, 수치 필드가
    // ReadOnly면 Unsupported, 묶음의 필드에 적지 못하면 DependencyFailed, 할당 실패. 실패하면 붙은
    // 것이 없다.
    Result<ObjectHandle> AddAttributeSet(TypeId type) noexcept;

    template <class Set>
    Result<ObjectHandle> AddAttributeSet() noexcept {
        return AddAttributeSet(TypeIdOf<Set>());
    }

    // 묶음을 뗀다. 그 수치를 바꾸던 효과는 남고, 다시 붙이면 다시 듣는다. 오류: 그런 묶음이 없으면
    // NotFound, 묶음의 hook 안이면 Busy, 등록되기 전이면 NotReady.
    Result<void> RemoveAttributeSet(TypeId type) noexcept;

    // type이나 그 파생 클래스의 묶음이다. 없으면 null이다.
    ObjectHandle FindAttributeSet(TypeId type) const noexcept;

    // --- 수치 ---

    // 수치의 값이다. 그 묶음이 없으면 비었다.
    Optional<AttributeValue> Attribute(const AttributeKey& attribute) const noexcept;

    // sourceTags와 targetTags를 가진 효과가 읽는 지금 값이다(UE EvaluateAttributeValueWithTags).
    // 태그 조건이 있는 변경은 이 컴포넌트의 태그 대신 이 둘로 본다. ClampCurrent는 부르지 않는다.
    // 수치가 없거나, 다른 태그 사전의 집합이거나, 유한한 값이 나오지 않으면 비었다.
    //
    // 사용 예(언데드를 때릴 때의 공격력을 보여 준다):
    //   const auto damage = abilities.AttributeWithTags(attack, myTags, undeadTags);
    Optional<float> AttributeWithTags(const AttributeKey& attribute,
                                      const tags::TagIdSet& sourceTags,
                                      const tags::TagIdSet& targetTags) const noexcept;

    // 바탕값을 쓴다(UE SetNumericAttributeBase). ClampBase가 자르고, 살아 있는 변경 위에서 지금
    // 값을 다시 센다. 값이 같으면 아무 일도 하지 않는다. 오류(값 그대로): 등록되기 전이면 NotReady,
    // 묶음이 없으면 NotFound, 유한하지 않은 값이면 InvalidArgument, 지금 값을 세는 가운데면
    // Busy, hook이 서로를 너무 깊이 부르면 CapacityExceeded, 묶음의 필드에 적지 못하면
    // DependencyFailed, 할당 실패.
    Result<void> SetAttributeBase(const AttributeKey& attribute, float value) noexcept;

    // 효과 없이 바탕값에 변경 하나를 바로 한다(UE ApplyModToAttribute). 0으로 나누면 그대로다.
    // 오류는 SetAttributeBase와 같다.
    //
    // 사용 예:
    //   (void)abilities.ApplyToAttribute(mana, AttributeOp::Add, -10.0f);
    Result<void> ApplyToAttribute(const AttributeKey& attribute, AttributeOp op,
                                  float magnitude) noexcept;

    // 지금 값이 바뀌면 부를 함수를 건다(UE GetGameplayAttributeValueChangeDelegate). 함께 바뀐
    // 수치를 모두 센 뒤에 부른다. 묶음이 없는 수치에도 걸 수 있다. 묶음이 붙고 떨어지는 것은 알리지
    // 않는다. 오류: 등록되기 전이면 NotReady, 빈 함수나 빈 수치면 InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
    //       allocator, [bar](const AttributeChange& change) noexcept { bar->Show(change.now); });
    //   auto watch = abilities.WatchAttribute(health, Move(function.Value()));
    Result<AbilityWatchHandle> WatchAttribute(const AttributeKey& attribute,
                                              AttributeWatcher&& function) noexcept;

    // --- 태그 ---

    // 받은 태그다. 효과가 준 것과 코드가 건 것이 함께 있다. 등록되기 전이면 null이다.
    const tags::TagIdSet* OwnedTags() const noexcept override;

    // 효과 없이 코드로 태그를 건다. 오류: 등록되기 전이면 NotReady, 태그 사전이 없는 World면
    // Unsupported, 사전에 없는 번호면 InvalidArgument, 수가 넘치면 Overflow, 할당 실패.
    Result<void> AddLooseTag(tags::TagId tag, uint32 count = 1) noexcept;

    // 코드로 건 태그를 푼다. 건 것보다 많이 풀면 Warning 뒤 건 것만 푼다. 효과가 준 태그는 줄지
    // 않는다. 오류: 등록되기 전이면 NotReady, 사전이 없으면 Unsupported, 없는 번호면
    // InvalidArgument.
    Result<void> RemoveLooseTag(tags::TagId tag, uint32 count = 1) noexcept;

    // tag와 그 하위 태그를 받은 수다. 모르는 번호면 0이다.
    uint32 TagCount(tags::TagId tag) const noexcept;

    // 태그의 수가 바뀌면 부를 함수를 건다(UE RegisterGameplayTagEvent). 하위 태그가 바뀌어도
    // 부른다. 오류: 등록되기 전이면 NotReady, 빈 함수나 사전에 없는 번호면 InvalidArgument, 사전이
    // 없으면 Unsupported, 할당 실패.
    Result<AbilityWatchHandle> WatchTag(tags::TagId tag, TagWatchKind kind,
                                        TagWatcher&& function) noexcept;

    // --- 효과 에셋 ---

    // 효과 에셋을 미리 읽는다(Docs/Design/Abilities 3.4절). 준 lease를 쥐고 있는 동안 에셋으로 바로
    // 적용할 수 있다. 오류: World에 등록되기 전이거나 AbilityWorldSubsystem이 없는 World면
    // NotReady, 비었거나 패키지 안의 하위 객체를 가리키면 InvalidArgument, 에셋을 읽을 곳이나 태그
    // 사전이 없는 World면 Unsupported, 목록에 없는 에셋이면 NotFound, 할당 실패. 읽다가 실패하면
    // lease가 알린다.
    //
    // 사용 예(무기를 들 때):
    //   auto lease = abilities.Preload(weapon.burn);
    //   if (lease) { burnLease_ = Move(lease.Value()); }
    Result<AbilityTemplateLease> Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept;

    // 미리 읽어 둔 effect를 쓸 값을 만든다. 오류: 비었거나 패키지 안의 하위 객체를 가리키면
    // InvalidArgument, 아직 읽지 않았으면 Warning 뒤 NotReady, 나머지는 사본으로 만드는
    // MakeEffectSpec과 같다.
    Result<AbilityEffectSpec> MakeEffectSpec(const SoftObjectRef<AbilityEffect>& effect,
                                             float level = 1.0f) noexcept {
        return MakeEffectSpec(effect, level, MakeEffectContext());
    }

    Result<AbilityEffectSpec> MakeEffectSpec(const SoftObjectRef<AbilityEffect>& effect,
                                             float level, AbilityEffectContext&& context) noexcept;

    // 미리 읽어 둔 effect를 이 컴포넌트에 적용한다. 원본도 이 컴포넌트다. 오류는 MakeEffectSpec과
    // ApplyEffect의 것이다.
    //
    // 사용 예:
    //   (void)abilities.ApplyEffect(potion.heal);
    Result<AbilityEffectApplied> ApplyEffect(const SoftObjectRef<AbilityEffect>& effect,
                                             float level = 1.0f) noexcept;

    // 시작할 때 거는 효과다. 게임 규칙을 정하는 쪽(서버나 혼자 하는 게임)만 건다.
    const Array<StartingEffect>& StartingEffects() const noexcept {
        return startingEffects_;
    }

    // 태그의 수에 따라 자신에게 효과를 거는 테이블이다(5.7절). 비었으면 없다. 게임 규칙을 정하는
    // 쪽만 쓰고, 처음 효과를 건 뒤부터 센다. 바꾸면 다음에 등록될 때부터 듣는다.
    const SoftObjectRef<TagEffectTable>& TagEffects() const noexcept {
        return tagEffects_;
    }

    // 처음 효과와 능력, 태그 효과 테이블을 모두 읽을 때까지 거짓이다.
    bool IsReadyToStart() const noexcept override;

    // --- 효과 ---

    // 이 컴포넌트가 효과를 쓸 때의 문맥이다(UE MakeEffectContext). instigator는 능력을 가진
    // Actor, causer는 몸 Actor다.
    AbilityEffectContext MakeEffectContext() const noexcept;

    // effects의 effect번째 효과를 쓸 값을 만든다(UE MakeOutgoingSpec). 이 컴포넌트의 태그와
    // snapshot인 수치를 지금 잡는다. 오류: 등록되기 전이면 NotReady, effects가 null이거나 없는
    // 번호이거나 유한하지 않은 레벨이거나 World와 다른 태그 사전으로 만든 사본이면
    // InvalidArgument, 할당 실패. 코드가 스스로 만든 사본의 연출은 저절로 미리 읽지 않는다.
    // 필요하면 AbilityCueSubsystem::PreloadCues에 effects->CueTags()를 준다.
    //
    // 사용 예:
    //   auto spec = abilities.MakeEffectSpec(burn, AbilityTemplateSet::Root, 3.0f);
    Result<AbilityEffectSpec> MakeEffectSpec(const SharedPtr<const AbilityTemplateSet>& effects,
                                             uint32 effect, float level) noexcept {
        return MakeEffectSpec(effects, effect, level, MakeEffectContext());
    }

    // 문맥을 고쳐 넘긴다. 예: causer를 화살로 바꾼다.
    Result<AbilityEffectSpec> MakeEffectSpec(const SharedPtr<const AbilityTemplateSet>& effects,
                                             uint32 effect, float level,
                                             AbilityEffectContext&& context) noexcept;

    // 효과를 이 컴포넌트에 적용한다(UE ApplyGameplayEffectSpecToSelf —
    // Docs/Design/Abilities 4.1절). spec은 바뀌지 않으므로 여러 대상에 다시 써도 된다. 대상의
    // 사정으로 적용하지 않은 것은 오류가 아니라 Refused다. 오류(이 효과가 한 일이 없다): 등록되기
    // 전이거나 World에 AbilityWorldSubsystem이 없으면 NotReady(편집 World가 그렇다), 묶음의
    // ClampCurrent 안이면 Busy, 태그 사전이 다르면 InvalidArgument, 태그 사전이 없는 World에 태그나
    // 능력을 주거나 능력을 막으면 Unsupported, 태그의 수가 넘치면 Overflow, 할당 실패.
    //
    // 사용 예:
    //   auto applied = abilities.ApplyEffect(spec.Value());
    //   if (applied && applied.Value().outcome == AbilityEffectOutcome::Attached) {
    //       buff_ = applied.Value().effect;
    //   }
    Result<AbilityEffectApplied> ApplyEffect(const AbilityEffectSpec& spec) noexcept;

    // 다른 AbilitySystemComponent target에 적용한다(UE ApplyGameplayEffectSpecToTarget). 효과의
    // 원본은 부른 컴포넌트가 아니라 spec을 만든 컴포넌트다. 오류: target이 사라졌으면 NotFound,
    // 나머지는 target에 ApplyEffect를 부른 것과 같다.
    Result<AbilityEffectApplied> ApplyEffectTo(ObjectHandle target,
                                               const AbilityEffectSpec& spec) noexcept;

    // data의 대상마다 spec을 적용한다(UE FGameplayAbilityTargetData::ApplyGameplayEffectSpec —
    // Docs/Design/Abilities 7.3절). 반환은 적용된 수다. 받지 않은 대상, 사라진 Actor, 능력 체계가
    // 없는 Actor는 세지 않고 넘어간다. 같은 Actor가 두 번 있으면 두 번 적용한다. spec의 문맥에 맞은
    // 자리나 시작점이 없으면 대상의 것을 적는다. attached를 주면 붙은 효과를 뒤에 더한다. 한 효과에
    // 쌓였으면 같은 것이 되풀이된다. 대상 하나에 적용한 뒤마다 적으므로, 적용이 부른 게임
    // 코드(능력의 OnEnd 등)가 attached를 돌거나 비워도 된다. 배열을 없애면 안 된다.
    //
    // 오류: 이 컴포넌트가 World에 없거나 World에 AbilityWorldSubsystem이 없으면 NotReady,
    // ClampCurrent나 계산 안이면 Busy, 할당 실패. 이 셋은 아무에게도 적용하기 전에 본다. 적용하다
    // 난 오류(ApplyEffect의 것)는 나머지 대상에 적용한 뒤 처음 것을 돌려준다. 그때 적용된 수는 알
    // 수 없지만 attached에는 붙은 것이 있다.
    Result<uint32> ApplyEffectToTargets(const AbilityTargetData& data,
                                        const AbilityEffectSpec& spec,
                                        Array<AbilityEffectHandle>* attached = nullptr) noexcept;

    // 붙은 효과에서 stacks개를 뺀다. 남은 것이 없으면 지운다. 일부만 빼면 시간은 그대로다. 오류:
    // NotReady, 없는 효과면 NotFound, stacks가 0이면 InvalidArgument, ClampCurrent 안이면 Busy,
    // 알림을 받는 쪽이 서로를 너무 깊이 부르면 CapacityExceeded.
    Result<void> RemoveEffect(const AbilityEffectHandle& effect,
                              uint32 stacks = AllStacks) noexcept;

    // query에 맞는 효과마다 stacks개를 뺀다(UE RemoveActiveEffects). 모두 고른 뒤에 뺀다. 반환: 뺀
    // 효과의 수다. 오류(그대로): NotReady, stacks가 0이거나 태그 조건이 있는 질의의 사전이 World와
    // 다르면 InvalidArgument, ClampCurrent 안이면 Busy, 알림을 받는 쪽이 서로를 너무 깊이 부르면
    // CapacityExceeded, 할당 실패.
    //
    // 사용 예: AbilityEffectQuery를 본다.
    Result<uint32> RemoveEffects(const AbilityEffectQuery& query,
                                 uint32 stacks = AllStacks) noexcept;

    // 효과 자신의 태그나 대상에 주는 태그 가운데 하나라도 tags에 들면 지운다(UE
    // RemoveActiveEffectsWithAppliedTags). 하위 태그도 든 것이다. 효과 자신의 태그만 보려면(UE
    // RemoveActiveEffectsWithTags) 질의의 assetTags를 쓴다. 태그 사전이 없는 World면 Unsupported,
    // 나머지는 위와 같다.
    Result<uint32> RemoveEffectsWithTags(const tags::TagIdSet& tags) noexcept;

    // 이 World의 태그 사전을 쓰는 빈 질의다. 칸을 채워 쓴다. 오류: NotReady, 태그 사전이 없는
    // World면 Unsupported.
    Result<AbilityEffectQuery> MakeEffectQuery() const noexcept;

    // 이 컴포넌트에 붙어 있는 효과인지다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasEffect(const AbilityEffectHandle& effect) const noexcept;

    // 쌓인 수다. 없는 효과면 0이다.
    uint32 EffectStackCount(const AbilityEffectHandle& effect) const noexcept;

    // 붙은 효과의 실행 사본과 적용 문맥이다. 없는 효과면 null이다. 이 컴포넌트의 효과가 다음에
    // 바뀔 때까지 읽는다.
    const AbilityEffectTemplate* EffectData(const AbilityEffectHandle& effect) const noexcept;
    const AbilityEffectContext* EffectContext(const AbilityEffectHandle& effect) const noexcept;

    // 붙은 효과의 레벨이다. 없는 효과면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> EffectLevel(const AbilityEffectHandle& effect) const noexcept;

    // 규칙이나 태그 조건이 효과가 준 것을 거두어 두었는지다(5.3절). 없는 효과면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsEffectInhibited(const AbilityEffectHandle& effect) const noexcept;

    // 남은 시간(초)이다. 끝이 없거나 없는 효과면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> EffectRemaining(const AbilityEffectHandle& effect) const noexcept;

    // 처음부터 끝까지의 기간(초)이다(UE GetActiveGameplayEffectTotalDuration). 끝이 없거나 없는
    // 효과면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> EffectDuration(const AbilityEffectHandle& effect) const noexcept;

    // 효과가 attribute를 바꾸는 크기다(UE GetGameplayEffectMagnitude). 쌓인 수를 곱한 것이다. 같은
    // 수치를 여러 번 바꾸면 첫째다. 바꾸지 않거나 없는 효과면 비었다.
    Optional<float> EffectMagnitude(const AbilityEffectHandle& effect,
                                    const AttributeKey& attribute) const noexcept;

    // 기간을 세기 시작한 World의 게임 시간(초)이다. 없는 효과면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<double> EffectStart(const AbilityEffectHandle& effect) const noexcept;

    // 붙어 있는 효과를 붙은 순서로 out 뒤에 더한다. 오류: NotReady, 할당 실패.
    Result<void> ActiveEffects(Array<AbilityEffectHandle>& out) const noexcept;

    // query에 맞는 것만 더한다. 오류(out 그대로): NotReady, 태그 조건이 있는 질의의 사전이 World와
    // 다르면 InvalidArgument, 할당 실패.
    Result<void> ActiveEffects(const AbilityEffectQuery& query,
                               Array<AbilityEffectHandle>& out) const noexcept;

    // 시작부터 끝까지의 기간(초)을 정한다. 이미 그만큼 지났으면 다음 처리에서 끝난다. 끝이 그대로면
    // 알리지 않는다. 쌓기나 끝남이 기간을 다시 셀 때는 효과의 원래 기간을 쓴다. 오류: NotReady,
    // NotFound, 끝이 없는 효과면 Unsupported, AbilityMinimumSeconds보다 짧거나 유한하지 않으면
    // InvalidArgument, ClampCurrent 안이면 Busy, 알림을 받는 쪽이 서로를 너무 깊이 부르면
    // CapacityExceeded.
    Result<void> SetEffectDuration(const AbilityEffectHandle& effect, float seconds) noexcept;

    // 기간에 seconds를 더한다. 음수면 줄이고, 남은 시간보다 많이 줄이면 다음 처리에서 끝난다. 오류:
    // 짧은 값을 받는 것만 빼고 위와 같다.
    Result<void> AddEffectDuration(const AbilityEffectHandle& effect, float seconds) noexcept;

    // 붙은 효과의 레벨을 바꾸고 크기를 다시 센다(UE SetActiveGameplayEffectLevel). 기간과 주기는
    // 그대로다. 오류(그대로): NotReady, NotFound, 유한하지 않거나 크기를 셈하지 못하면
    // InvalidArgument, ClampCurrent 안이면 Busy, 알림을 받는 쪽이 서로를 너무 깊이 부르면
    // CapacityExceeded, 할당 실패.
    Result<void> SetEffectLevel(const AbilityEffectHandle& effect, float level) noexcept;

    // 붙은 효과에 쓰는 쪽이 넣는 크기를 바꾸고 다시 센다(UE UpdateActiveGameplayEffectSetByCaller).
    // 오류: 사전에 없는 태그나 빈 이름이면 InvalidArgument, 나머지는 위와 같다.
    Result<void> SetEffectCallerValue(const AbilityEffectHandle& effect, tags::TagId tag,
                                      float value) noexcept;
    Result<void> SetEffectCallerValue(const AbilityEffectHandle& effect, Name name,
                                      float value) noexcept;

    // 붙은 효과 하나의 일을 알릴 함수를 건다(UE FActiveGameplayEffectEvents). Removed를 마지막으로
    // 스스로 풀린다. 이 효과가 다른 적용을 막은 것(Blocked)은 WatchEffects만 듣는다. 오류:
    // NotReady, 없는 효과면 NotFound, 빈 함수면 InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   auto function = AbilitySystemComponent::EffectWatcher::TryCreate(
    //       allocator, [icon](const AbilityEffectEvent& event) noexcept {
    //           icon->SetCount(event.kind == AbilityEffectEventKind::Removed ? 0 : event.stacks);
    //       });
    //   auto watch = abilities.WatchEffect(buff_, Move(function.Value()));
    Result<AbilityWatchHandle> WatchEffect(const AbilityEffectHandle& effect,
                                           EffectWatcher&& function) noexcept;

    // 이 컴포넌트가 받은 모든 효과의 일과, 이 컴포넌트가 원본인 효과가 적용되고 실행된 일
    // (AppliedToTarget, ExecutedOnTarget)을 알릴 함수를 건다. 오류: NotReady, 빈 함수면
    // InvalidArgument, 할당 실패.
    Result<AbilityWatchHandle> WatchEffects(EffectWatcher&& function) noexcept;

    // --- 능력 ---

    // 시작할 때 받는 능력이다. 처음 효과를 건 뒤에 받는다. 게임 규칙을 정하는 쪽만 받는다.
    const Array<StartingAbility>& StartingAbilities() const noexcept {
        return startingAbilities_;
    }

    // 능력을 받는다(UE GiveAbility — Docs/Design/Abilities 6.3절). 아직 읽지 않은 에셋이면 읽기
    // 시작한다. 그동안의 시작은 NotReady로 거절되고, 준비되면 Granted를 알린다. 읽거나 만들지
    // 못하면 Error 뒤 빼고 Removed를 알린다. 같은 능력을 여러 번 받아도 된다. 능력이나 그 알림의
    // 함수 안에서 부르면 바깥의 부르기가 모두 끝난 뒤에 받는다. handle은 바로 준다.
    // 오류: 등록되기 전이거나 World에 AbilityWorldSubsystem이 없으면 NotReady, 게임 규칙을 정하는
    // 쪽이 아니거나 태그 사전이나 에셋을 읽을 곳이 없는 World면 Unsupported, 비었거나 패키지 안의
    // 하위 객체를 가리키거나 유한하지 않은 레벨이거나 options의 태그가 사전에 없으면
    // InvalidArgument,
    // 목록에 없는 에셋이면 NotFound, CanActivate나 크기 계산 안이면 Busy, 능력들이 서로를 끝없이
    // 주면 CapacityExceeded, 할당 실패.
    //
    // 사용 예(무기를 들 때):
    //   auto given = abilities.GiveAbility(weapon.fire, weapon.level, {.sourceObject = weapon});
    //   if (given) { fire_ = given.Value(); }
    //   ...
    //   (void)abilities.RemoveAbility(fire_);
    Result<AbilityHandle> GiveAbility(const SoftObjectRef<AbilityDefinition>& definition,
                                      float level = 1.0f,
                                      const AbilityGrantOptions& options = {}) noexcept;

    // 이미 만든 사본으로 받는다. definition은 BuildAbilityDefinitionTemplateSet으로 만든 것이어야
    // 한다. 아니거나 World와 다른 태그 사전이면 InvalidArgument다. 연출은 저절로 미리 읽지
    // 않는다(MakeEffectSpec과 같다). 나머지는 위와 같다.
    Result<AbilityHandle> GiveAbility(const SharedPtr<const AbilityTemplateSet>& definition,
                                      float level = 1.0f,
                                      const AbilityGrantOptions& options = {}) noexcept;

    // 능력을 뺀다. 능력이나 그 알림의 함수 안이면 받을 때처럼 미룬다. 오류: NotReady, 없는 능력이면
    // NotFound, Busy, CapacityExceeded, 할당 실패.
    Result<void> RemoveAbility(const AbilityHandle& ability,
                               AbilityRemoval how = AbilityRemoval::Cancel) noexcept;

    // 받은 능력인지다. 아직 읽고 있는 능력도 참이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasAbility(const AbilityHandle& ability) const noexcept;

    // 돌고 있는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsAbilityActive(const AbilityHandle& ability) const noexcept;

    // 받은 레벨이다. 없는 능력이면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> AbilityLevel(const AbilityHandle& ability) const noexcept;

    // 이 능력을 준 효과다(EffectGrantAbilities — 5.9절). 효과가 떨어진 뒤에도 남은 능력이면 그
    // 효과의 handle이 그대로다. 없는 능력이거나 효과가 준 것이 아니면 비었다.
    AbilityEffectHandle AbilityGrantingEffect(const AbilityHandle& ability) const noexcept;

    // 능력의 실행 사본이다. 없거나 아직 읽고 있는 능력이면 null이다. 능력을 빼거나,
    // 에디터에서 다시 저장한 새 사본으로 바뀔 때까지 읽는다. 바뀌는 때는 능력의 함수나 감시자를
    // 부르지 않는 때뿐이다(3.7절).
    const AbilityDefinitionTemplate* AbilityData(const AbilityHandle& ability) const noexcept;

    // 능력의 객체다. PerExecution이면 조건을 묻는 데만 쓰는 객체다. 없거나 아직 읽고 있는 능력이면
    // null이다. 에디터에서 능력을 다시 저장하면 새 객체로 바뀐다(3.7절).
    ObjectHandle AbilityObject(const AbilityHandle& ability) const noexcept;

    // 받은 능력을 받은 순서로 out 뒤에 더한다. 오류: NotReady, 할당 실패.
    Result<void> GivenAbilities(Array<AbilityHandle>& out) const noexcept;

    // 능력을 시작시킨다(UE TryActivateAbility — 6.4절). 게임의 사정으로 시작하지 않은 것은 오류가
    // 아니라 Refused이고 Failed를 알린다. 오류: NotReady, 없거나 빼기로 한 능력이면 NotFound, Busy,
    // 능력 객체를 만들거나 태그를 걸지 못하면 그 오류, 할당 실패.
    //
    // 사용 예:
    //   const auto activated = abilities.TryActivate(dash_);
    //   if (activated && activated.Value().IsStarted()) { ... }
    Result<AbilityActivation> TryActivate(const AbilityHandle& ability) noexcept;

    // 코드가 고른 능력을 이벤트로 시작시킨다(UE TriggerAbilityFromGameplayEvent). 정의의 triggers와
    // 상관없다. 이벤트는 부르는 동안만 쓴다. 미룬 시작은 베껴 둔다. 오류는 위의 것과, 태그가
    // 비었거나 World의 태그 사전 것이 아니면 InvalidArgument, 미뤄야 하는데 베낄 수 없으면
    // Unsupported.
    Result<AbilityActivation> TryActivate(const AbilityHandle& ability,
                                          const AbilityEventData& event) noexcept;

    // 이벤트를 받는다(UE HandleGameplayEvent — Docs/Design/Abilities 6.6절). triggers에 이 태그나
    // 상위 태그의 Event가 있는 능력을 받은 순서로 시작시킨다. 아직 읽고 있는 능력은 듣지 않는다.
    // 반환: 시작한 수다. 막힌 것은 Failed로 알린다. 하나가 오류여도 나머지는 시작시키고 Error를
    // 남긴다. 오류: NotReady, Busy, 태그가 비었거나 World의 태그 사전 것이 아니면 InvalidArgument.
    // Actor에 보내려면 SendAbilityEvent를 쓴다.
    Result<uint32> SendEvent(const AbilityEventData& event) noexcept;

    // 지금 시작하면 될지를 묻는다(UE CanActivateAbility). 시작하지도 알리지도 않는다. 반환: 막는
    // 까닭이다. 시작할 수 있으면 None이다. 화면의 버튼과 AI가 쓴다. 오류는 위와 같다.
    //
    // 사용 예:
    //   const auto blocked = abilities.CanActivate(dash_);
    //   button->SetEnabled(blocked && blocked.Value() == AbilityFailure::None);
    Result<AbilityFailure> CanActivate(const AbilityHandle& ability) noexcept;

    // CanActivate와 같은 조건을 막혀도 끝까지 보고, 조건마다 영어 한 줄을 out 뒤에 더한다
    // (Docs/Design/Abilities 11.1.1절). 까닭이 여럿이면 한 번에 다 보인다. 진단용이고 글의 모양은
    // 바뀔 수 있다. 반환: 막는 첫 까닭이고 CanActivate의 답과 같다. 오류는 위와 같고 그때 out은
    // 그대로다. 능력의 PrepareCost, CanPayExtraCost, CanActivate를 부른다. 이미 돌고 있는 능력이면
    // 도는 객체의 것을 부를 수 있다.
    //
    // 사용 예:
    //   StringBuilder<> text(allocator);
    //   (void)abilities.ExplainActivation(fireball_, text);
    //   Log::Info(LogMyGame, "{Reasons}", text.View());
    Result<AbilityFailure> ExplainActivation(const AbilityHandle& ability,
                                             StringBuilderBase& out) noexcept;

    // 능력의 남은 재사용 대기다(UE GetCooldownTimeRemainingAndDuration — 6.5절). 대기 중이
    // 아니거나 없거나 아직 읽고 있는 능력이면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<AbilityCooldownTime> CooldownRemaining(const AbilityHandle& ability) const noexcept;

    // definition으로 받은 능력 가운데 먼저 받은 것을 시작시킨다. 빼기로 한 것은 건너뛴다. 오류:
    // 비었거나 패키지 안의 하위 객체를 가리키면 InvalidArgument, 나머지는 TryActivate와 같다.
    Result<AbilityActivation>
    TryActivateDefinition(const SoftObjectRef<AbilityDefinition>& definition) noexcept;

    // tags를 모두 가진 능력을 받은 순서로 시작시킨다. tags가 비었으면 아무것도 시작시키지 않는다.
    // 반환: 시작한 수다. 오류: NotReady, Busy, World와 다른 태그 사전이면 InvalidArgument, 할당
    // 실패. 하나가 오류여도 나머지는 시작시키고 Error를 남긴다.
    Result<uint32> TryActivateByTags(const tags::TagIdSet& tags) noexcept;

    // 능력을 취소한다(UE CancelAbilityHandle). 능력이 SetCancelable(false)를 불렀으면 그대로다.
    // 반환: 취소한 수다. PerExecution이면 여럿일 수 있다. 오류: NotReady, NotFound, Busy, 할당
    // 실패.
    Result<uint32> CancelAbility(const AbilityHandle& ability) noexcept;

    // 도는 능력 가운데 with의 태그를 하나라도 가졌고 without의 태그는 하나도 없는 것을 취소한다(UE
    // CancelAbilities). null이면 보지 않는다. ignored는 그대로 둔다. 모두 고른 뒤에 취소한다.
    // 반환과 오류는 위와 같고, World와 다른 태그 사전이면 InvalidArgument다.
    //
    // 사용 예(기절하면 공격을 끊는다):
    //   (void)abilities.CancelAbilities(&attacks);
    Result<uint32> CancelAbilities(const tags::TagIdSet* with,
                                   const tags::TagIdSet* without = nullptr,
                                   const AbilityHandle& ignored = {}) noexcept;

    // 태그를 가진 능력이 시작하지 못하게 한다(UE BlockAbilitiesWithTags). 하위 태그도 막힌다. 막은
    // 수를 세므로 막은 만큼 풀어야 한다. 도는 능력은 그대로다. 오류: NotReady, World와 다른 태그
    // 사전이면 InvalidArgument, 태그 사전이 없으면 Unsupported, 계산이나 CanActivate 안이면 Busy,
    // Overflow, 할당 실패(그대로).
    Result<void> BlockAbilities(const tags::TagIdSet& tags) noexcept;

    // BlockAbilities로 막은 것을 푼다. 막은 적이 없는 태그가 있으면 Warning을 남긴다. 능력이 막은
    // 것은 풀지 않는다. 오류는 할당 실패를 빼고 위와 같다.
    Result<void> UnblockAbilities(const tags::TagIdSet& tags) noexcept;

    // 능력의 태그가 막혔는지다. World와 다른 태그 사전이면 거짓이다.
    bool AreAbilitiesBlocked(const tags::TagIdSet& tags) const noexcept;

    // 모든 능력의 새 시작을 막거나 푼다(UE SetUserAbilityActivationInhibited). 컷신이나 메뉴에서
    // 쓴다. 도는 능력은 그대로다. 막힌 동안 스스로 시작하려던 passive와 TagPresent의 능력은 풀 때
    // 다시 시작해 본다. 오류: 등록되기 전이면 NotReady, 계산이나 CanActivate 안이면 Busy.
    Result<void> SetActivationInhibited(bool inhibited) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsActivationInhibited() const noexcept;

    // 이 컴포넌트의 능력이 받아지고, 빠지고, 시작하고, 비용을 내고, 실패하고, 끝난 것을 알릴 함수를
    // 건다. 오류: NotReady, 빈 함수면 InvalidArgument, 할당 실패.
    //
    // 사용 예:
    //   auto function = AbilitySystemComponent::AbilityWatcher::TryCreate(
    //       allocator, [hud](const AbilityEvent& event) noexcept {
    //           if (event.kind == AbilityEventKind::Failed) { hud->Explain(event.reasons); }
    //       });
    //   auto watch = abilities.WatchAbilities(Move(function.Value()));
    Result<AbilityWatchHandle> WatchAbilities(AbilityWatcher&& function) noexcept;

    // 이 컴포넌트가 받는 이벤트(SendAbilityEvent)를 들을 함수를 건다(UE
    // GenericGameplayEventCallbacks). exact가 거짓이면 tag의 하위 태그도 듣는다. 이벤트로 시작하는
    // 능력이 모두 시작한 뒤에 부른다. 시작하는 동안 건 함수는 그 이벤트를 받지 않는다. 능력
    // 안에서는 WaitEventTask가 낫다. 이벤트는 부르는 동안만 유효하다. 오류: NotReady, 태그 사전이
    // 없으면 Unsupported, 사전에 없는 태그나 빈 함수면 InvalidArgument, 할당 실패.
    Result<AbilityWatchHandle> WatchEvents(tags::TagId tag, EventWatcher&& function,
                                           bool exact = false) noexcept;

    // --- 한꺼번에 주기(Docs/Design/Abilities 11.2.1절) ---

    // kit의 수치 묶음, 효과, 능력을 그 순서로 모두 받는다(Lyra ULyraAbilitySet의
    // GiveToAbilitySystem). 다 읽은 에셋이면 이 안에서 모두 주고, 아니면 다 읽은 프레임에 준다.
    // 읽지 못하면 Error를 남기고 뺀다. 하나를 주지 못해도 나머지는 주고, 주지 못한 것은 Error나
    // Warning으로 남긴다. 같은 kit을 여러 번 받아도 된다. 이미 가진 수치 묶음은 그대로 쓴다.
    // Actor의 OnAwake처럼 이 컴포넌트가 깨어나기 전에 받으면 attributeSets의 묶음이 붙은 뒤에 준다.
    // 오류: GiveAbility의 것과, 묶음의 hook 안이면 Busy.
    //
    // 사용 예(무기를 들고 놓을 때):
    //   auto given = abilities.GiveKit(axe.kit, {.sourceObject = axe});
    //   if (given) { kit_ = given.Value(); }
    //   ...
    //   (void)abilities.RemoveKit(kit_);
    Result<AbilityKitHandle> GiveKit(const SoftObjectRef<AbilityKit>& kit,
                                     const AbilityKitOptions& options = {}) noexcept;

    // 이미 만든 사본으로 받는다. kit은 BuildAbilityKitTemplateSet으로 만든 것이어야 한다. 아니거나
    // World와 다른 태그 사전이면 InvalidArgument다. 연출은 저절로 미리 읽지 않는다(MakeEffectSpec과
    // 같다). 나머지는 위와 같다.
    Result<AbilityKitHandle> GiveKit(const SharedPtr<const AbilityTemplateSet>& kit,
                                     const AbilityKitOptions& options = {}) noexcept;

    // kit이 준 능력, 효과, 수치 묶음을 그 순서로 거둔다. 능력은 how대로 뺀다. 효과는 kit이 늘린
    // 만큼만 쌓인 수를 뺀다. 다른 kit도 준 수치 묶음은 마지막 kit을 뺄 때 뗀다. 즉시 효과가 바꾼
    // 것은 되돌리지 않는다. 오류: NotReady, 없는 kit이면 NotFound, 태그 사전이 없는 World면
    // Unsupported, 계산이나 묶음의 hook 안이거나 저장한 상태로 바꾸는 가운데면 Busy.
    Result<void> RemoveKit(const AbilityKitHandle& kit,
                           AbilityRemoval how = AbilityRemoval::Cancel) noexcept;

    // 받은 kit인지다. 아직 읽고 있는 것도 참이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasKit(const AbilityKitHandle& kit) const noexcept;

    // 다 읽어 모두 주었는지다. 없는 kit이면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsKitReady(const AbilityKitHandle& kit) const noexcept;

    // 받은 kit의 에셋이다. 없는 kit이거나 에셋 없이 만든 사본이면 비었다.
    AssetId KitAsset(const AbilityKitHandle& kit) const noexcept;

    // 받을 때 준 AbilityKitOptions::sourceObject다. 없는 kit이면 null이다.
    ObjectHandle KitSourceObject(const AbilityKitHandle& kit) const noexcept;

    // 받은 kit을 받은 순서로 out 뒤에 더한다. 오류: NotReady, 할당 실패.
    Result<void> GivenKits(Array<AbilityKitHandle>& out) const noexcept;

    // kit으로 받은 것 가운데 첫째다. 저장하는 것(AbilityKitOptions::savable)을 먼저 찾는다. 그래서
    // 게임 기능이 같은 에셋을 주었어도 장비를 다시 채우는 코드는 자기 것을 찾는다. 없으면 비었다.
    AbilityKitHandle FindKit(const SoftObjectRef<AbilityKit>& kit) const noexcept;

    // --- 저장(Docs/Design/Abilities 10장) ---

    // 지금의 수치, 능력, 효과, 받은 kit, 코드가 건 태그를 저장할 값으로 옮긴다. 게임을 바꾸지
    // 않는다. 도는 능력은 받은 것만 남는다. 에셋의 savable을 끈 효과와 태그 효과 테이블이 건
    // 효과는 뺀다. 에셋 없이 만든 효과와 능력, kit도 뺀다. 그때는 Warning이다. 오류: 아직 시작하지
    // 않은 컴포넌트면 NotReady, 크기 계산이나 묶음의 hook 안이거나 kit을 주거나 거두는 가운데거나
    // 복구하는 가운데면 Busy, options의 질의가 다른 태그 사전의 것이면 InvalidArgument, 할당 실패.
    //
    // 사용 예(세이브 게임에 넣고, 불러온 뒤 되돌린다):
    //   auto saved = abilities.SaveState();
    //   if (saved) { save.abilities = Move(saved.Value()); }
    //   ...
    //   auto lease = abilities.PreloadState(save.abilities);
    //   // lease.Value().IsFinished()가 참이 된 뒤
    //   const auto report = abilities.RestoreState(save.abilities, lease.Value());
    Result<AbilitySaveState> SaveState(const AbilitySaveOptions& options = {}) const noexcept;

    // state가 가리키는 에셋을 읽기 시작한다. 읽을 수 없는 에셋이 있어도 lease는 끝나고, 그 항목은
    // 복구할 때 뺀다. 오류: 등록되기 전이거나 World에 AbilityWorldSubsystem이 없으면 NotReady,
    // 할당 실패.
    Result<AbilityStateLease> PreloadState(const AbilitySaveState& state) noexcept;

    // 지금 상태를 버리고 state로 바꾼다. 도는 능력은 취소되고, 붙은 효과는 까닭 Restored로
    // 떨어진다. 되돌아온 효과는 Applied 대신 Restored를 알린다. 받은 kit의 handle은 돌아온 것이면
    // 그대로 듣는다. AbilityKitOptions::savable을 끄고 받은 kit은 버리지 않는다. 그것이 준 수치
    // 묶음과 효과도 붙은 채고, 저장한 효과가 그 효과에 쌓이면 StacksChanged만 알린다. 수치 묶음은
    // kit의 것만 붙이므로 코드가 붙이는 묶음은 먼저 붙인다. 부르는 동안 state와 lease를 바꾸지
    // 않는다. 바꾸는 동안 도는 게임 코드가 이 컴포넌트에 효과나 능력을 새로 주려 하면 Busy다.
    //
    // 반환: 되돌리지 못한 것의 수다. 있으면 Warning도 남긴다. 오류: 묶음을 만들기 전이거나
    // lease가 끝나지 않았거나 World에 AbilityWorldSubsystem이 없거나 그 사이 컴포넌트가 떠났으면
    // NotReady, 이 컴포넌트의 능력·효과·알림이 돌거나 kit을 주거나 거두는
    // 가운데면 Busy, 게임 규칙을 정하는 쪽이 아니면
    // Unsupported, lease가 다른 상태의 것이면 InvalidArgument, 할당 실패. 컴포넌트가 떠난 것이
    // 아니면 아무것도 바뀌지 않았다.
    Result<AbilityRestoreReport> RestoreState(const AbilitySaveState& state,
                                              const AbilityStateLease& lease) noexcept;

    // World 상태를 저장할 때(WorldSave 모듈) 이 컴포넌트의 상태도 함께 담는지다. 켜 두면 Actor가
    // 레벨과 함께 돌아올 때 SaveState와 RestoreState를 부르지 않아도 처음 효과와 능력 대신 저장한
    // 상태로 시작한다. 기본은 끔이다. 게임이 만든 Actor는 Actor::SetSavesWithWorld도 켠다. 켜면 이
    // Actor의 Movable 루트의 위치도 저장된다.
    bool SavesWithWorld() const noexcept {
        return savesWithWorld_;
    }

    void SetSavesWithWorld(bool saves) noexcept {
        ChangeField(&AbilitySystemComponent::AssignSavesWithWorld, saves);
    }

    // --- 입력(Docs/Design/Abilities 6.7절) ---

    // 입력을 누르고 뗀다(UE AbilityLocalInputPressed, AbilityLocalInputReleased). 플레이어의 입력은
    // BindInput이 대신 부른다. AI와 화면의 버튼은 직접 부른다. 짝으로 부른다. 태그마다 누른 수를
    // 세므로 여럿이 누르면 마지막이 뗄 때 뗀 것이다. 누르지 않은 것을 떼면 아무 일도 없다.
    //
    // 누르면 inputTag가 tag인 능력을 받은 순서로, 돌면 OnInputPressed를 부르고 아니면 정의의
    // inputStart대로 시작시킨다. 떼면 누를 때 있던 능력 가운데 도는 것의 OnInputReleased를 부른다.
    // 오류: NotReady, 태그 사전이 없는 World면 Unsupported, 사전에 없는 태그면 InvalidArgument,
    // 계산이나 CanActivate 안이면 Busy, 누른 수가 넘치면 Overflow, 입력을 듣는 능력이 서로를 너무
    // 깊이 부르면 CapacityExceeded, 할당 실패. 오류면 누른 수는 그대로다. 능력 하나가 시작하지 못한
    // 것은 Failed로 알린다.
    //
    // 사용 예(AI가 방아쇠를 당긴다):
    //   (void)abilities.PressInput(primaryInput.Id());
    //   ...
    //   (void)abilities.ReleaseInput(primaryInput.Id());
    Result<void> PressInput(tags::TagId tag) noexcept;
    Result<void> ReleaseInput(tags::TagId tag) noexcept;

    // inputTag가 tag나 그 하위 태그인 능력의 새 시작을 모두 막는다(UE BlockAbilityByInputID). 도는
    // 능력과 그 신호는 그대로다. 막은 수를 세므로 막은 만큼 풀어야 한다. 막은 적이 없는 것을 풀면
    // Warning을 남긴다. 오류는 PressInput과 같다.
    Result<void> BlockInput(tags::TagId tag) noexcept;
    Result<void> UnblockInput(tags::TagId tag) noexcept;

    // tag나 그 상위 태그가 막혔는지다.
    bool IsInputBlocked(tags::TagId tag) const noexcept;

    // 능력이 듣는 입력을 바꾼다. tag가 비면 듣지 않는다. 눌린 채 바꾸면 도는 능력은 뗀 신호를 받고,
    // 새 입력은 다시 눌러야 듣는다. 오류: 없는 능력이면 NotFound, 나머지는 PressInput과 같다.
    Result<void> SetAbilityInputTag(const AbilityHandle& ability, tags::TagId tag) noexcept;
    // 능력이 듣는 입력이다. 없는 능력이거나 듣지 않으면 비었다.
    tags::TagId AbilityInputTag(const AbilityHandle& ability) const noexcept;

    // inputMap의 액션을 input에 잇는다(UE BindAbilityActivationToInputComponent). 표를 다 읽은 뒤에
    // 잇는다. 읽거나 잇지 못하면 Error를 남긴다. 이을 때 이미 누르고 있던 액션은 다시 눌러야
    // 듣는다. 멈춤을 풀 때 누르고 있던 것도 그렇다. 한 번에 하나만 이으므로 앞의 이음은 푼다. 뒤에
    // 실패해도 그렇다. 위의 층이 막거나 input이 사라져 World의 프레임 하나 동안 이벤트가 끊기면 뗀
    // 것으로 한다. 오류: NotReady, inputMap을 고르지 않았으면 NotFound, 다른 World의
    // 것이면 InvalidArgument, 계산 안이면 Busy, AbilityWorldSubsystem::Preload의 오류, 할당 실패.
    //
    // 사용 예:
    //   void Hero::OnSetupPlayerInput(InputComponent& input) noexcept {
    //       (void)abilities.BindInput(input);
    //   }
    Result<void> BindInput(InputComponent& input) noexcept;

    // BindInput을 풀고, 그 입력으로 눌린 것을 모두 뗀다. 직접 부른 PressInput은 그대로다. 이은 것이
    // 없으면 아무 일도 하지 않는다. 오류: NotReady, 계산 안이면 Busy.
    Result<void> UnbindInput() noexcept;

    // --- 확인(Docs/Design/Abilities 7.2절) ---

    // 확인이나 취소를 기다리는 능력에 답한다(UE LocalInputConfirm, LocalInputCancel). 플레이어의
    // 확인 버튼과 취소 버튼이 부른다. 답하는 동안 새로 기다리기 시작한 것은 듣지 않는다. 반환: 답을
    // 들은 수다. 오류: NotReady, 태그 사전이 없는 World면 Unsupported, 계산이나 CanActivate 안이면
    // Busy, 답을 듣는 쪽이 서로를 너무 깊이 부르면 CapacityExceeded.
    //
    // 사용 예(조준하고 있지 않으면 Esc가 메뉴를 연다):
    //   const auto cancelled = abilities.CancelTargeting();
    //   if (!cancelled || cancelled.Value() == 0) { OpenMenu(); }
    Result<uint32> Confirm() noexcept;
    Result<uint32> CancelTargeting() noexcept;

    // --- 연출 신호 ---

    // 이 컴포넌트가 신호를 보낼 때의 값이다. 일으킨 Actor와 옮긴 Actor는 MakeEffectContext와 같다.
    AbilityCueParameters MakeCueParameters() const noexcept;

    // 연출 신호를 한 번 보낸다(UE ExecuteGameplayCue — Docs/Design/Abilities 8.2절). 게임 결과는
    // 바뀌지 않는다. 오류: 등록되기 전이거나 World에 AbilityWorldSubsystem이 없으면 NotReady, 태그
    // 사전이 없는 World면 Unsupported, 사전에 없는 태그면 InvalidArgument.
    //
    // 사용 예:
    //   (void)abilities.ExecuteCue(swing, abilities.MakeCueParameters());
    Result<void> ExecuteCue(tags::TagId tag, const AbilityCueParameters& parameters = {}) noexcept;

    // 이어지는 신호를 켠다(UE AddGameplayCue). 켜 둔 동안 이 컴포넌트는 tag를 갖는다. 같은 태그를
    // 여럿이 켰으면 마지막 것을 끌 때 신호가 끝난다. 오류: ExecuteCue의 것과, 태그의 수가 넘치면
    // Overflow, 할당 실패.
    //
    // 사용 예:
    //   auto cue = abilities.AddCue(shield, abilities.MakeCueParameters());
    //   ...
    //   (void)abilities.RemoveCue(cue.Value());
    Result<AbilityCueHandle> AddCue(tags::TagId tag,
                                    const AbilityCueParameters& parameters = {}) noexcept;

    // AddCue로 켠 신호를 끈다. 오류: 등록되기 전이면 NotReady, 이미 껐거나 다른 컴포넌트의 것이면
    // NotFound.
    Result<void> RemoveCue(const AbilityCueHandle& cue) noexcept;

    // --- Sparks가 듣는 event(Docs/Design/Abilities 9.4절) ---
    // 일어난 순서로 온다. C++는 WatchAbilities와 WatchEffects를 쓴다. 컴포넌트가 World를 떠나며
    // 생긴 일은 오지 않을 수 있다.

    // 받아서 쓸 준비가 되었다, 뺐다, 시작했다, 비용을 냈다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "ability,definition")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&> abilityGranted;
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "ability,definition")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&> abilityRemoved;
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "ability,definition")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&> abilityActivated;
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "ability,definition")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&> abilityCommitted;
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities",
                   Params = "ability,definition,cancelled")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&, bool> abilityEnded;
    // 시작하지 못했다. reasons는 까닭의 태그다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities",
                   Params = "ability,definition,failure,reasons")
    Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&, AbilityFailure,
          const tags::TagSet&>
        abilityFailed;
    // 이 컴포넌트에 붙거나 쌓였다. 즉시 효과면 실행했다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "notice")
    Event<const AbilityEffectNotice&> effectApplied;
    // 이 컴포넌트가 쓴 효과가 어딘가에 적용되었다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "notice")
    Event<const AbilityEffectNotice&> effectAppliedToTarget;
    // 그 밖의 일이다. notice의 Kind로 가른다.
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "notice")
    Event<const AbilityEffectNotice&> effectUpdated;
    ROCKS_PROPERTY(ScriptAssignable, Category = "Abilities", Params = "notice")
    Event<const AbilityEffectNotice&> effectRemoved;

    // --- Sparks가 부르는 함수(Docs/Design/Abilities 9.4절) ---
    // C++의 같은 이름 함수를 부른다. 오류면 Warning을 남기고 거짓, 0, 빈 값을 준다.

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "OwnerActor")
    WeakObjectRef<Actor> ScriptOwnerActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AvatarActor")
    WeakObjectRef<Actor> ScriptAvatarActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetActors")
    bool ScriptSetActors(WeakObjectRef<Actor> owner, WeakObjectRef<Actor> avatar) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Attribute")
    Optional<AttributeValue> ScriptAttribute(const AttributeRef& attribute) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AttributeWithTags")
    Optional<float> ScriptAttributeWithTags(const AttributeRef& attribute,
                                            const tags::TagSet& sourceTags,
                                            const tags::TagSet& targetTags) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAttributeBase")
    bool ScriptSetAttributeBase(const AttributeRef& attribute, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ApplyToAttribute")
    bool ScriptApplyToAttribute(const AttributeRef& attribute, AttributeOp op,
                                float magnitude) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddAttributeSet")
    WeakObjectRef<AttributeSet> ScriptAddAttributeSet(ClassRef<AttributeSet> type) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "FindAttributeSet")
    WeakObjectRef<AttributeSet> ScriptFindAttributeSet(ClassRef<AttributeSet> type) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveAttributeSet")
    bool ScriptRemoveAttributeSet(ClassRef<AttributeSet> type) noexcept;

    // 비었거나 모르는 태그면 조용히 거짓과 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "HasTag")
    bool ScriptHasTag(const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "TagCount")
    int32 ScriptTagCount(const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "OwnedTags")
    tags::TagSet ScriptOwnedTags() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddLooseTag")
    bool ScriptAddLooseTag(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveLooseTag")
    bool ScriptRemoveLooseTag(const tags::Tag& tag) noexcept;

    // 감시 객체다. 같은 것을 부르면 같은 객체이고, 컴포넌트가 World를 떠날 때까지 산다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "WatchAttribute")
    WeakObjectRef<AttributeWatch> ScriptWatchAttribute(const AttributeRef& attribute) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "WatchTag")
    WeakObjectRef<TagWatch> ScriptWatchTag(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "WatchEvent")
    WeakObjectRef<AbilityEventWatch> ScriptWatchEvent(const tags::Tag& tag, bool exact) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Preload")
    WeakObjectRef<AbilityPreload>
    ScriptPreload(const SoftObjectRef<AbilityEffect>& effect) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SaveState")
    AbilityStateData ScriptSaveState() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RestoreState")
    WeakObjectRef<AbilityRestore> ScriptRestoreState(const AbilityStateData& state) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "MakeEffectSpec")
    WeakObjectRef<AbilityEffectSpecObject>
    ScriptMakeEffectSpec(const SoftObjectRef<AbilityEffect>& effect, float level) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ApplyEffect")
    Optional<AbilityEffectApplied> ScriptApplyEffect(const SoftObjectRef<AbilityEffect>& effect,
                                                     float level) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveEffect")
    bool ScriptRemoveEffect(const AbilityEffectHandle& effect) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveEffectStacks")
    bool ScriptRemoveEffectStacks(const AbilityEffectHandle& effect, int32 stacks) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveEffects")
    int32 ScriptRemoveEffects(const AbilityScriptEffectQuery& query) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveEffectsWithTags")
    int32 ScriptRemoveEffectsWithTags(const tags::TagSet& tags) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ActiveEffects")
    Array<AbilityEffectHandle> ScriptActiveEffects() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ActiveEffectsMatching")
    Array<AbilityEffectHandle>
    ScriptActiveEffectsMatching(const AbilityScriptEffectQuery& query) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectAsset")
    SoftObjectRef<AbilityEffect>
    ScriptEffectAsset(const AbilityEffectHandle& effect) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectStackCount")
    int32 ScriptEffectStackCount(const AbilityEffectHandle& effect) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectMagnitude")
    Optional<float> ScriptEffectMagnitude(const AbilityEffectHandle& effect,
                                          const AttributeRef& attribute) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectInstigator")
    WeakObjectRef<Actor> ScriptEffectInstigator(const AbilityEffectHandle& effect) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectCauser")
    WeakObjectRef<Actor> ScriptEffectCauser(const AbilityEffectHandle& effect) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "EffectSourceObject")
    WeakObjectRef<Object>
    ScriptEffectSourceObject(const AbilityEffectHandle& effect) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetEffectDuration")
    bool ScriptSetEffectDuration(const AbilityEffectHandle& effect, float seconds) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddEffectDuration")
    bool ScriptAddEffectDuration(const AbilityEffectHandle& effect, float seconds) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetEffectLevel")
    bool ScriptSetEffectLevel(const AbilityEffectHandle& effect, float level) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetEffectCallerValue")
    bool ScriptSetEffectCallerValue(const AbilityEffectHandle& effect, const tags::Tag& tag,
                                    float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetEffectCallerValueByName")
    bool ScriptSetEffectCallerValueByName(const AbilityEffectHandle& effect, StringView name,
                                          float value) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "GiveAbility")
    Optional<AbilityHandle> ScriptGiveAbility(const SoftObjectRef<AbilityDefinition>& definition,
                                              float level) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "GiveAbilityWith")
    Optional<AbilityHandle>
    ScriptGiveAbilityWith(const SoftObjectRef<AbilityDefinition>& definition, float level,
                          const AbilityScriptGrant& grant) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveAbility")
    bool ScriptRemoveAbility(const AbilityHandle& ability) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveAbilityWhenEnded")
    bool ScriptRemoveAbilityWhenEnded(const AbilityHandle& ability) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GivenAbilities")
    Array<AbilityHandle> ScriptGivenAbilities() const noexcept;
    // tags를 모두 가진 능력이다. 비었으면 아무것도 고르지 않는다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilitiesWithTags")
    Array<AbilityHandle> ScriptAbilitiesWithTags(const tags::TagSet& tags) const noexcept;
    // definition으로 받은 것 가운데 첫째다. 없으면 로그 없이 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "FindAbility")
    Optional<AbilityHandle>
    ScriptFindAbility(const SoftObjectRef<AbilityDefinition>& definition) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilityAsset")
    SoftObjectRef<AbilityDefinition>
    ScriptAbilityAsset(const AbilityHandle& ability) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilityTags")
    tags::TagSet ScriptAbilityTags(const AbilityHandle& ability) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilityObject")
    WeakObjectRef<Ability> ScriptAbilityObject(const AbilityHandle& ability) const noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "GiveKit")
    Optional<AbilityKitHandle> ScriptGiveKit(const SoftObjectRef<AbilityKit>& kit) noexcept;
    // sourceObject는 kit을 준 물건이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "GiveKitFrom")
    Optional<AbilityKitHandle> ScriptGiveKitFrom(const SoftObjectRef<AbilityKit>& kit,
                                                 WeakObjectRef<Object> sourceObject) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveKit")
    bool ScriptRemoveKit(const AbilityKitHandle& kit) noexcept;
    // 도는 능력은 끝난 뒤에 뺀다. 효과와 수치 묶음은 바로 거둔다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveKitWhenEnded")
    bool ScriptRemoveKitWhenEnded(const AbilityKitHandle& kit) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GivenKits")
    Array<AbilityKitHandle> ScriptGivenKits() const noexcept;
    // kit으로 받은 것 가운데 첫째다. 없으면 로그 없이 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "FindKit")
    Optional<AbilityKitHandle> ScriptFindKit(const SoftObjectRef<AbilityKit>& kit) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "KitAsset")
    SoftObjectRef<AbilityKit> ScriptKitAsset(const AbilityKitHandle& kit) const noexcept;

    // 오류면 Refused다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ActivateAbility")
    AbilityActivationOutcome ScriptActivateAbility(const AbilityHandle& ability) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ActivateAbilityFromEvent")
    AbilityActivationOutcome
    ScriptActivateAbilityFromEvent(const AbilityHandle& ability,
                                   const AbilityScriptEvent& eventData) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ActivateAbilityByDefinition")
    AbilityActivationOutcome
    ScriptActivateAbilityByDefinition(const SoftObjectRef<AbilityDefinition>& definition) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ActivateAbilitiesByTags")
    int32 ScriptActivateAbilitiesByTags(const tags::TagSet& tags) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SendEvent")
    int32 ScriptSendEvent(const AbilityScriptEvent& eventData) noexcept;
    // 막는 까닭이다. 묻지 못한 오류면 Rejected다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CanActivate")
    AbilityFailure ScriptCanActivate(const AbilityHandle& ability) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CancelAbility")
    int32 ScriptCancelAbility(const AbilityHandle& ability) noexcept;
    // 빈 집합은 보지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CancelAbilities")
    int32 ScriptCancelAbilities(const tags::TagSet& with, const tags::TagSet& without) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "BlockAbilities")
    bool ScriptBlockAbilities(const tags::TagSet& tags) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UnblockAbilities")
    bool ScriptUnblockAbilities(const tags::TagSet& tags) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AreAbilitiesBlocked")
    bool ScriptAreAbilitiesBlocked(const tags::TagSet& tags) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetActivationInhibited")
    bool ScriptSetActivationInhibited(bool inhibited) noexcept;

    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PressInput")
    bool ScriptPressInput(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ReleaseInput")
    bool ScriptReleaseInput(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "BlockInput")
    bool ScriptBlockInput(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UnblockInput")
    bool ScriptUnblockInput(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "IsInputBlocked")
    bool ScriptIsInputBlocked(const tags::Tag& tag) const noexcept;
    // tag가 비면 듣지 않는다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetAbilityInputTag")
    bool ScriptSetAbilityInputTag(const AbilityHandle& ability, const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilityInputTag")
    tags::Tag ScriptAbilityInputTag(const AbilityHandle& ability) const noexcept;
    // pawn이 지금 플레이어의 입력을 받는 컴포넌트에 잇는다. 빙의할 때마다 부른다. 플레이어가
    // 조종하지 않으면 Warning을 남기고 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "BindPlayerInput")
    bool ScriptBindPlayerInput(WeakObjectRef<Actor> pawn) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "UnbindInput")
    bool ScriptUnbindInput() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Confirm")
    int32 ScriptConfirm() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "CancelTargeting")
    int32 ScriptCancelTargeting() noexcept;

    // 일으킨 Actor와 옮긴 Actor를 채운 값이다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "MakeCue")
    AbilityScriptCue ScriptMakeCue() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ExecuteCue")
    bool ScriptExecuteCue(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "ExecuteCueWith")
    bool ScriptExecuteCueWith(const tags::Tag& tag, const AbilityScriptCue& cue) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddCue")
    Optional<AbilityCueHandle> ScriptAddCue(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "AddCueWith")
    Optional<AbilityCueHandle> ScriptAddCueWith(const tags::Tag& tag,
                                                const AbilityScriptCue& cue) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "RemoveCue")
    bool ScriptRemoveCue(const AbilityCueHandle& cue) noexcept;

    // --- IAbilitySystemOwner ---

    ObjectHandle AbilitySystemHandle() const noexcept override {
        return Handle();
    }

protected:
    Result<void> OnRegister() noexcept override;
    Result<void> OnAwake() noexcept override;
    void OnStart() noexcept override;
    void OnUnregister() noexcept override;
    bool SavesField(const Guid& field) const noexcept override;
    Result<void> OnSavingWorldState() noexcept override;
    void OnWorldStateSaved() noexcept override;
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    friend class detail::AbilityList;
    friend class detail::AttributeTable;
    friend struct detail::AbilitySystemAccess;

    // World 상태에서 받은 상태로 바꾸고 받은 것을 비운다. 반환: 컴포넌트가 World에 남는지다.
    bool RestoreReceivedState(detail::AbilitySystemState& state) noexcept;
    void DropSavedState() noexcept;
    // 태그 함수의 공통 검사다.
    Result<void> CheckTagUse(tags::TagId tag) const noexcept;
    Result<void> CheckCueUse(tags::TagId tag) const noexcept;
    ObjectHandle LiveActor(ObjectHandle actor) const noexcept;
    // 이 컴포넌트에 붙어 있는 효과다. 없으면 null이다.
    const detail::ActiveEffect* FindEffect(const AbilityEffectHandle& effect) const noexcept;
    // 받은 능력이다. 없으면 null이다.
    const detail::AbilityGrant* FindGrant(const AbilityHandle& ability) const noexcept;
    // 받은 kit이다. 없으면 null이다.
    const detail::GivenKit* FindGivenKit(const AbilityKitHandle& kit) const noexcept;
    // 이 컴포넌트의 태그와 사전이 같은지다. 오류: NotReady, Unsupported, InvalidArgument.
    Result<void> CheckDictionary(const tags::TagIdSet& tags) const noexcept;
    // 능력을 줄 수 있는지다.
    Result<void> CheckGive(float level = 1.0f) const noexcept;
    // 붙어 있는 효과의 번호다. 오류: NotReady, NotFound.
    Result<uint64> EffectSerial(const AbilityEffectHandle& effect) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "attributeSets", Edit, Category = "Abilities",
                   Help = "Attribute sets this component creates when it wakes up.")
    Array<AttributeSetEntry> attributeSets_;
    ROCKS_SETTER(AssignAttributeSets, attributeSets_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "startingEffects", Edit, Category = "Abilities",
                   Help = "Effects this component applies to itself when it starts.")
    Array<StartingEffect> startingEffects_;
    ROCKS_SETTER(AssignStartingEffects, startingEffects_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "tagEffects", Edit, Category = "Abilities",
                   Help = "Table that applies effects to this component by how many times it has "
                          "each tag.")
    SoftObjectRef<TagEffectTable> tagEffects_;
    ROCKS_SETTER(AssignTagEffects, tagEffects_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "startingAbilities", Edit, Category = "Abilities",
                   Help = "Abilities this component gives itself when it starts.")
    Array<StartingAbility> startingAbilities_;
    ROCKS_SETTER(AssignStartingAbilities, startingAbilities_)

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "inputMap", Edit, Category = "Abilities",
                   Help = "Input actions that press the input tags of abilities. The pawn binds it "
                          "with BindInput.")
    SoftObjectRef<AbilityInputMap> inputMap_;
    ROCKS_SETTER(AssignInputMap, inputMap_)

    ROCKS_PROPERTY(
        ReadOnly, Notify, SaveGame, Name = "savesWithWorld", ScriptWritable, Edit,
        Category = "Saving",
        Help = "Saves the attributes, effects, abilities and kits with the world state. The "
               "component restores them when its actor comes back.")
    bool savesWithWorld_ = false;
    ROCKS_SETTER(AssignSavesWithWorld, savesWithWorld_)

    // World 상태와 함께 담는 상태가 있는지다. 담는 동안과, 받아서 복구하기 전에만 참이다.
    ROCKS_PROPERTY(ReadOnly, Notify, SaveGame, Name = "hasSavedState")
    bool hasSavedState_ = false;
    ROCKS_PROPERTY(ReadOnly, Notify, SaveGame, Name = "savedState")
    AbilitySaveState savedState_;

    // 붙은 묶음 객체다. 저장하지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "attributeSetObjects")
    ObjectRefArray<AttributeSet> attributeSetObjects_;
    // 받은 능력의 객체다. 저장하지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "abilityObjects")
    ObjectRefArray<Ability> abilityObjects_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // savedState_를 담으려고 채웠다. 받은 것이 아니다.
    ROCKS_NATIVE() bool filledSavedState_ = false;
    // 등록되어 있는 동안만 있다.
    ROCKS_NATIVE() SharedPtr<detail::AbilitySystemState> state_;
    // SetActors로 정한 것이다. null이면 이 컴포넌트의 Actor다.
    ROCKS_NATIVE() ObjectHandle ownerActor_;
    ROCKS_NATIVE() ObjectHandle avatarActor_;
};

} // namespace rocks
