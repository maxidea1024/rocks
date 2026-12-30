#pragma once

#include <Abilities/AttributeKey.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

namespace detail {
class AbilityScriptWatches;
class AbilitySystemState;
} // namespace detail

// 수치 하나를 듣는 Sparks 객체다(UE UAbilityAsync_WaitAttributeChanged — Docs/Design/Abilities
// 9.4절). AbilitySystemComponent의 WatchAttribute가 준다. 컴포넌트가 World를 떠날 때까지 살고, 같은
// 수치면 같은 객체다. C++는 AbilitySystemComponent::WatchAttribute에 함수를 건다.
//
// 사용 예(Sparks):
//   var HealthWatch: AttributeWatch? = null;
//   on Start() { HealthWatch = System?.WatchAttribute(Health); }
//   on HealthWatch.ValueChanged(old: float32, now: float32) { ShowHealth(now); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AttributeWatch final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AttributeWatch(Allocator& allocator) noexcept;
    ~AttributeWatch() noexcept;

    // 지금 값이 바뀌었다. 묶음이 붙고 떨어지는 것은 알리지 않는다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "old,now") Event<float, float> valueChanged;

    // 지금 값과 바탕값이다. 수치가 없으면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) float Value() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) float BaseValue() const noexcept;
    // 컴포넌트가 이 수치를 가졌는지다. 묶음은 나중에 붙을 수 있다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasAttribute() const noexcept;

private:
    friend class detail::AbilityScriptWatches;

    ROCKS_NATIVE() WeakPtr<detail::AbilitySystemState> state_;
    ROCKS_NATIVE() AttributeKey attribute_;
};

} // namespace rocks
