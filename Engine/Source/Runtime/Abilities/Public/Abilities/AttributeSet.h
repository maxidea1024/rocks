#pragma once

#include <Abilities/AttributeExecution.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeRef.h>
#include <Abilities/AttributeStackRule.h>
#include <Abilities/AttributeValue.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilitySystemComponent;
struct AttributeScriptExecution;

namespace detail {
class AttributeTable;
struct AttributeSetRecord;
} // namespace detail

// 수치의 묶음이다(UE UAttributeSet — Docs/Design/Abilities 2.1절). 파생 클래스의 AttributeValue
// 필드 하나가 수치 하나다. AbilitySystemComponent가 만들고 갖는다. 필드는 읽기만 하고, 바꿀 때는
// 컴포넌트를 부른다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class HealthSet : public AttributeSet {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit HealthSet(Allocator& allocator) noexcept : AttributeSet(allocator) {}
//
//       ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue health{100.0f};
//       ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue maxHealth{100.0f};
//
//       float ClampBase(const AttributeKey& attribute, float value) const noexcept override {
//           return Is(attribute, health) ? math::Clamp(value, 0.0f, maxHealth.currentValue)
//                                        : value;
//       }
//   };
//
// 수치 필드에 ReadOnly를 붙이지 않는다. 컴포넌트가 리플렉션으로 적으므로 붙이면 Error 뒤 묶음을
// 만들지 못한다. hook 안에서 컴포넌트의 SetAttributeBase를 불러도 된다. 단 ClampCurrent 안에서는
// 어느 컴포넌트든 Busy다. 묶음을 붙이거나 떼는 것도 Busy다.
//
// Sparks 클래스가 파생하면 hook의 기본 본문이 같은 일의 Receive 함수를 부른다(9.6절). C++ 클래스가
// hook을 재정의하고 기반을 부르지 않으면 그 클래스를 파생한 Sparks의 Receive 함수는 불리지 않는다.
//
// 사용 예(Sparks):
//   class ManaSet : AttributeSet {
//       var Mana: AttributeValue = AttributeValue(BaseValue: 50.0);
//       var MaxMana: AttributeValue = AttributeValue(BaseValue: 100.0);
//
//       override fn ReceiveClampBase(attribute: AttributeRef, value: float32): Result<float32> {
//           if (IsAttribute(attribute, "Mana")) {
//               return Math.Clamp(value, 0.0, MaxMana.CurrentValue);
//           }
//
//           return value;
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract, ScriptType, ScriptExtensible, ScriptWorldAccess)
class ROCKS_ABILITIES_API AttributeSet : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AttributeSet(Allocator& allocator) noexcept;
    ~AttributeSet() noexcept;

    // 이 묶음이 붙은 컴포넌트다. 붙어 있지 않으면 null이다.
    AbilitySystemComponent* AbilitySystem() const noexcept;

    // 이 묶음의 필드 member의 수치다. 컴포넌트에 붙어 있을 때만 안다. 아니면 비었다.
    AttributeKey KeyOf(const AttributeValue& member) const noexcept;

    // attribute가 이 묶음의 필드 member인지다. hook이 어느 수치인지 가릴 때 쓴다.
    bool Is(const AttributeKey& attribute, const AttributeValue& member) const noexcept {
        return attribute.IsValid() && KeyOf(member) == attribute;
    }

    // 바탕값을 쓰기 직전이다(UE PreAttributeBaseChange). 돌려준 값을 쓴다. 체력처럼 영구히 줄고
    // 느는 수치를 여기서 자른다. 유한하지 않은 값을 돌려주면 Error 뒤 쓰지 않는다.
    virtual float ClampBase(const AttributeKey& attribute, float value) const noexcept;

    // 지금 값을 쓰기 직전이다(UE PreAttributeChange). 자른 값은 보이는 값일 뿐이다. 다음에 셀 때는
    // 자르지 않은 값에서 다시 센다. 유한하지 않은 값을 돌려주면 Error 뒤 앞의 값을 지킨다.
    virtual float ClampCurrent(const AttributeKey& attribute, float value) const noexcept;

    // 바탕값이 바뀌었다(UE PostAttributeBaseChange). 지금 값도 이미 새 값이다.
    virtual void OnBaseChanged(const AttributeKey& attribute, float old, float now) noexcept;

    // 지금 값이 바뀌었다(UE PostAttributeChange). 함께 바뀐 다른 수치도 모두 새 값이다.
    virtual void OnCurrentChanged(const AttributeKey& attribute, float old, float now) noexcept;

    // 즉시 효과나 주기 효과가 바탕값을 바꾸기 직전이다(UE PreGameplayEffectExecute). 거짓이면 이
    // 변경만 하지 않는다. magnitude를 고쳐 크기를 바꿔도 된다. 유한하지 않으면 Error 뒤 하지
    // 않는다. 다른 칸을 고친 것은 보지 않는다.
    virtual bool CanExecute(AttributeExecution& execution) noexcept;

    // 즉시 효과나 주기 효과가 바탕값을 바꾼 뒤다(UE PostGameplayEffectExecute). 잘려서 값이
    // 그대로여도 부른다. 받은 피해를 체력으로 옮기는 일을 여기서 한다.
    //
    // 사용 예:
    //   if (Is(execution.attribute, damage)) {
    //       const float taken = execution.now;
    //       (void)AbilitySystem()->SetAttributeBase(KeyOf(damage), 0.0f);
    //       (void)AbilitySystem()->SetAttributeBase(KeyOf(health), health.baseValue - taken);
    //   }
    virtual void OnEffectExecuted(const AttributeExecution& execution) noexcept;

    // 이 수치에 붙은 변경 가운데 무엇을 셀지다(UE OnAttributeAggregatorCreated). 묶음을 붙일 때
    // 수치마다 한 번 묻는다.
    virtual AttributeStackRule StackRule(const AttributeKey& attribute) const noexcept;

    // --- Sparks가 재정의하는 함수(9.6절) ---
    //
    // 위 hook의 기본 본문이 부른다. 재정의한 것만 부른다. 답하지 못하면 묶음마다 한 번 Warning을
    // 남긴다. 두 자르기와 ReceiveStackRule은 자기 필드를 쓰거나 무엇을 바꾸는
    // 함수를 부르지 못한다. 컴파일러가 막는다.

    // 오류로 끝나면 자르지 않은 값을 쓴다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<float> ReceiveClampBase(const AttributeRef& attribute,
                                           float value) const noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<float> ReceiveClampCurrent(const AttributeRef& attribute,
                                              float value) const noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveBaseChanged(const AttributeRef& attribute, float old, float now) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveCurrentChanged(const AttributeRef& attribute, float old,
                                       float now) noexcept;

    // CanExecute다. 거짓이거나 오류로 끝나면 이 변경만 하지 않는다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> ReceiveCanExecute(const AttributeScriptExecution& execution) noexcept;
    // ReceiveCanExecute가 허락한 다음에 묻는다. 돌려준 크기로 바꾼다. 오류는 위와 같다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<float>
    ReceiveExecutionMagnitude(const AttributeScriptExecution& execution) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveEffectExecuted(const AttributeScriptExecution& execution) noexcept;

    ROCKS_FUNCTION(ScriptOverridable)
    virtual AttributeStackRule ReceiveStackRule(const AttributeRef& attribute) const noexcept;

    // --- Sparks가 부르는 함수(9.6절) ---
    //
    // 묶음이 붙어 있는 동안만 듣는다.

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "AbilitySystem")
    WeakObjectRef<AbilitySystemComponent> ScriptAbilitySystem() const noexcept;
    // 이 묶음의 수치 name이다. 이름은 ASCII 대소문자를 가리지 않는다. 없으면 Warning 뒤 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Attribute")
    AttributeRef ScriptAttribute(StringView name) const noexcept;
    // attribute가 이 묶음의 수치 name인지다. 그런 수치가 없으면 Warning 뒤 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "IsAttribute")
    bool ScriptIsAttribute(const AttributeRef& attribute, StringView name) const noexcept;

private:
    friend class detail::AttributeTable;

    struct Member {
        AttributeKey key{};
        const AttributeValue* value = nullptr;
    };

    // 이 객체 안에 있는 수치 필드의 자리다. 붙어 있는 동안만 있다.
    ROCKS_NATIVE() Array<Member> members_;
    // 붙어 있는 자리다. AttributeTable이 갖는다. 붙어 있지 않으면 null이다.
    ROCKS_NATIVE() detail::AttributeSetRecord* record_ = nullptr;
};

} // namespace rocks
