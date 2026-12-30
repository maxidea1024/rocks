#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/Script/AbilityScriptEvent.h>
#include <Abilities/Script/AbilityTargets.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

class AbilitySystemComponent;
class AttributeSet;

namespace detail {
class AbilityObjectKeeper;
class AbilityRestoreBoard;
class AbilityWaitBoard;
struct AbilityObjectRecord;
} // namespace detail

// 능력 컴포넌트를 아직 모르는 Sparks가 쓰는 World 객체다(UE UAbilitySystemBlueprintLibrary —
// Docs/Design/Abilities 9.3절). C++는 FindAbilitySystem과 SendAbilityEvent를 바로 쓴다.
//
// 사용 예(Sparks):
//   let abilities = World.System<AbilityWorldSystem>();
//   let system = abilities.Find(victim) ?? return;
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityWorldSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityWorldSystem(Allocator& allocator) noexcept;
    ~AbilityWorldSystem() noexcept;

    // target의 능력 컴포넌트다. Actor나 컴포넌트를 받는다. 없으면 null이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<AbilitySystemComponent> Find(WeakObjectRef<Object> target) const noexcept;

    // target의 능력 체계에 이벤트를 보낸다. 시작한 능력의 수다. 능력 체계가 없는 대상이면 로그 없이
    // 0이고, 이벤트가 잘못됐으면 Warning을 남기고 0이다.
    ROCKS_FUNCTION(ScriptCallable)
    int32 SendEvent(WeakObjectRef<Object> target,
                    const AbilityScriptEvent& eventData) const noexcept;

    // 빈 대상 목록이다. 다음 프레임의 스크립트 단계까지 산다. 만들지 못하면 Warning을 남기고
    // null이다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AbilityTargets> MakeTargets() const noexcept;

    // --- 수치 ---

    // set의 수치 name을 가리키는 값이다. 그런 수치가 없으면 Warning을 남기고 비었다. 되풀이해 쓰는
    // 수치는 @edit var로 두고 에디터에서 고르는 편이 낫다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    AttributeRef MakeAttribute(ClassRef<AttributeSet> set, StringView name) const noexcept;

    // 정해진 수치인지다. 그 이름의 수치가 정말 있는지는 보지 않는다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsAttributeSet(const AttributeRef& attribute) const noexcept {
        return !attribute.IsNull();
    }

    // 같은 수치인지다. 파생 묶음으로 가리켜도 같은 수치면 같다. 풀리지 않는 값은 어느 것과도 같지
    // 않다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameAttribute(const AttributeRef& left, const AttributeRef& right) const noexcept;

    // 에셋에 적는 이름이다. 정하지 않은 수치면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    String AttributeName(const AttributeRef& attribute) const noexcept;

    // --- handle ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameAbility(const AbilityHandle& left, const AbilityHandle& right) const noexcept {
        return left == right;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameEffect(const AbilityEffectHandle& left,
                      const AbilityEffectHandle& right) const noexcept {
        return left == right;
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameKit(const AbilityKitHandle& left, const AbilityKitHandle& right) const noexcept {
        return left == right;
    }

    // 정해진 handle인지다. 아직 있는지는 모른다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsAbilitySet(const AbilityHandle& ability) const noexcept {
        return !ability.IsNull();
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsEffectSet(const AbilityEffectHandle& effect) const noexcept {
        return !effect.IsNull();
    }

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsKitSet(const AbilityKitHandle& kit) const noexcept {
        return !kit.IsNull();
    }

    // --- 이 모듈의 안쪽 ---

    // record를 owner가 World에 있는 동안 붙잡는다. owner가 비면 다음 프레임의 스크립트 단계까지다.
    // 오류: World를 놓았으면 NotReady, owner가 이미 사라졌으면 Destroyed, 할당 실패.
    Result<void> Keep(const SharedPtr<detail::AbilityObjectRecord>& record,
                      ObjectHandle owner) const noexcept;

    // 이 World의 기다리기를 스크립트에 알리는 곳이다(9.5절). World를 놓았으면 null이다.
    const SharedPtr<detail::AbilityWaitBoard>& WaitBoard() const noexcept {
        return waits_;
    }

    // 이 World의 스크립트가 부른 복구다(10.3절). World를 놓았으면 null이다.
    const SharedPtr<detail::AbilityRestoreBoard>& RestoreBoard() const noexcept {
        return restores_;
    }

protected:
    Result<void> OnBound() noexcept override;
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    void Warn(StringView function, ErrorCode error) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    // World에 묶인 동안만 있다.
    ROCKS_NATIVE() UniquePtr<detail::AbilityObjectKeeper> keeper_;
    ROCKS_NATIVE() SharedPtr<detail::AbilityWaitBoard> waits_;
    ROCKS_NATIVE() SharedPtr<detail::AbilityRestoreBoard> restores_;
};

} // namespace rocks
