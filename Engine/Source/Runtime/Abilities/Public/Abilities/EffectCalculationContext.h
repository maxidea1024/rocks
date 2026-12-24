#pragma once

#include <Abilities/AttributeReadOptions.h>
#include <Abilities/EffectCaptureIndex.h>
#include <Abilities/EffectSpecView.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {
class AbilitySystemState;
class CapturedAttribute;
class EffectAttachment;
} // namespace detail

// 직접 짠 계산이 보는 것이다(UE FGameplayEffectCustomExecutionParameters의 읽는 쪽 —
// Docs/Design/Abilities 5.5절). 부르는 동안만 쓴다.
//
// 사용 예:
//   const float armor = context.Read(armor_).ValueOr(0.0f);
class ROCKS_ABILITIES_API EffectCalculationContext : public EffectSpecView {
public:
    // 효과를 받는 컴포넌트다.
    const AbilitySystemComponent& Target() const noexcept;

    // 효과를 쓴 컴포넌트다. 사라졌거나 원본이 없는 효과면 null이다.
    const AbilitySystemComponent* Source() const noexcept;

    // 적용할 때 잡은 대상의 태그다.
    const tags::TagIdSet& TargetTags() const noexcept;

    // 잡은 수치의 값이다. 원본이나 대상에 그 수치가 없으면 비었다. 묶음의 ClampCurrent를 거치지
    // 않은 값이고 유한하지 않을 수 있다. 말하지 않은 수치를 읽으면 Fatal이다.
    Optional<float> Read(EffectCaptureIndex capture,
                         const AttributeReadOptions& options = {}) const noexcept;

protected:
    friend class detail::EffectAttachment;
    friend class detail::EffectSpecState;

    // captured는 효과의 captures와 짝이 맞는다.
    EffectCalculationContext(const detail::AbilitySystemState& target,
                             const detail::EffectSpecState& spec,
                             Span<const detail::CapturedAttribute> captured) noexcept
        : EffectSpecView(spec), target_(target), captured_(captured) {
    }

    ~EffectCalculationContext() = default;

    const detail::AbilitySystemState& target_;

private:
    Span<const detail::CapturedAttribute> captured_;
};

} // namespace rocks
