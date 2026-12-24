#pragma once

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/AttributeChange.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/AttributeSet.h>
#include <Abilities/AttributeSetEntry.h>
#include <Abilities/AttributeValue.h>
#include <Abilities/IAbilitySystemOwner.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Tags/ITagOwner.h>

namespace rocks {

namespace detail {
class AbilitySystemState;
struct AbilitySystemAccess;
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
ROCKS_CLASS(DisplayName = "Ability System", Category = "Abilities")
class ROCKS_ABILITIES_API AbilitySystemComponent : public GameplayTasksComponent,
                                                   public tags::ITagOwner,
                                                   public IAbilitySystemOwner {
    ROCKS_GENERATED_BODY()

public:
    using AttributeWatcher = Function<void(const AttributeChange&)>;
    using TagWatcher = Function<void(const TagCountChange&)>;

    explicit AbilitySystemComponent(Allocator& allocator) noexcept;
    ~AbilitySystemComponent() noexcept override;

    // --- Actor ---

    // 능력을 가진 Actor와 능력이 움직이는 몸 Actor를 정한다(UE InitAbilityActorInfo). 부르지
    // 않으면 둘 다 이 컴포넌트의 Actor다. null이면 그 자리는 이 컴포넌트의 Actor다.
    //
    // 사용 예(PlayerState가 가진 능력을 새 Pawn에 잇는다):
    //   abilities.SetActors(playerState, pawn);
    void SetActors(ObjectHandle owner, ObjectHandle avatar) noexcept;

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

    // --- 효과 ---

    // 이 컴포넌트가 효과를 쓸 때의 문맥이다(UE MakeEffectContext). instigator는 능력을 가진
    // Actor, causer는 몸 Actor다.
    AbilityEffectContext MakeEffectContext() const noexcept;

    // effects의 effect번째 효과를 쓸 값을 만든다(UE MakeOutgoingSpec). 이 컴포넌트의 태그와
    // snapshot인 수치를 지금 잡는다. 오류: 등록되기 전이면 NotReady, effects가 null이거나 없는
    // 번호이거나 유한하지 않은 레벨이거나 World와 다른 태그 사전으로 만든 사본이면
    // InvalidArgument, 할당 실패.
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

    // --- IAbilitySystemOwner ---

    ObjectHandle AbilitySystemHandle() const noexcept override {
        return Handle();
    }

protected:
    Result<void> OnRegister() noexcept override;
    Result<void> OnAwake() noexcept override;
    void OnUnregister() noexcept override;
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

private:
    friend class detail::AttributeTable;
    friend struct detail::AbilitySystemAccess;

    // 태그 함수의 공통 검사다.
    Result<void> CheckTagUse(tags::TagId tag) const noexcept;
    ObjectHandle LiveActor(ObjectHandle actor) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "attributeSets", Edit, Category = "Abilities",
                   Help = "Attribute sets this component creates when it wakes up.")
    Array<AttributeSetEntry> attributeSets_;
    ROCKS_SETTER(AssignAttributeSets, attributeSets_)

    // 붙은 묶음 객체다. 저장하지 않는다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "attributeSetObjects")
    ObjectRefArray<AttributeSet> attributeSetObjects_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // 등록되어 있는 동안만 있다.
    ROCKS_NATIVE() SharedPtr<detail::AbilitySystemState> state_;
    // SetActors로 정한 것이다. null이면 이 컴포넌트의 Actor다.
    ROCKS_NATIVE() ObjectHandle ownerActor_;
    ROCKS_NATIVE() ObjectHandle avatarActor_;
};

} // namespace rocks
