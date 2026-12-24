#pragma once

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/EffectRuleState.h>
#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {
class AbilitySystemState;
class EffectSpecState;
struct EffectRuleCalls;
} // namespace detail

// 규칙과 조건이 불릴 때 보는 것이다(Docs/Design/Abilities 5.1절). 부르는 동안만 쓴다.
//
// 사용 예(대상이 맞을 때마다 세는 규칙):
//   void CountHitsRuntime::OnExecuted(EffectRuleContext& context) const noexcept {
//       if (auto* const state = context.State<CountHitsState>()) {
//           ++state->hits;
//       }
//   }
class ROCKS_ABILITIES_API EffectRuleContext {
public:
    EffectRuleContext(const EffectRuleContext&) = delete;
    EffectRuleContext& operator=(const EffectRuleContext&) = delete;

    // 효과를 받는 컴포넌트다.
    AbilitySystemComponent& Target() const noexcept;

    // 붙은 효과다. 즉시 효과이거나 아직 붙기 전이면 비었다.
    AbilityEffectHandle Effect() const noexcept {
        return effect_;
    }

    // 이번 적용의 사본이다. 에셋을 고쳐 다시 읽은 효과가 쌓였으면 규칙이 들어 있던 사본과 다르다.
    const AbilityEffectTemplate& Data() const noexcept;
    const AbilityEffectContext& Context() const noexcept;
    float Level() const noexcept;
    uint32 StackCount() const noexcept;

    // 원본의 태그다. 원본 Actor, 효과 자신, 이번 적용에만 더한 태그를 합친 것이다.
    const tags::TagIdSet& SourceTags() const noexcept;

    // 대상의 지금 태그다. 다음에 대상의 태그가 바뀔 때까지 읽는다.
    const tags::TagIdSet& TargetTags() const noexcept;

    // 쓰는 쪽이 넣은 값이다. 넣지 않았으면 비었다.
    Optional<float> CallerValue(tags::TagId tag) const noexcept;
    Optional<float> CallerValue(Name name) const noexcept;

    // 이 규칙의 CreateState가 만든 상태다. T는 그때 만든 형식이어야 한다. 상태가 없으면
    // null이다.
    template <class T>
    T* State() const noexcept {
        return static_cast<T*>(state_);
    }

    // 0 이상 1 미만의 난수다. 대상 컴포넌트마다 흐름이 하나이고, World::Seed가 같으면 같은 순서로
    // 나온다.
    float RandomFloat() const noexcept;

    // 이 효과가 지금 억제되어 있는지다. 붙은 효과가 아니거나 이미 떨어졌으면 거짓이다.
    bool IsInhibited() const noexcept;

    // 이 효과를 억제하거나 푼다. 태그 조건이 맞지 않으면 풀어도 억제된 채다. 오류: 붙은 효과가
    // 아니면 Unsupported, 이미 떨어졌으면 NotFound, 수치를 세는 가운데면 Busy, 할당 실패(다시 주지
    // 못하면 억제된 채다).
    Result<void> SetInhibited(bool inhibited) const noexcept;

private:
    friend struct detail::EffectRuleCalls;

    EffectRuleContext(detail::AbilitySystemState& owner, const detail::EffectSpecState& spec,
                      const AbilityEffectHandle& effect, EffectRuleState* state) noexcept
        : owner_(owner), spec_(spec), effect_(effect), state_(state) {
    }

    detail::AbilitySystemState& owner_;
    const detail::EffectSpecState& spec_;
    AbilityEffectHandle effect_;
    EffectRuleState* state_ = nullptr;
};

} // namespace rocks
