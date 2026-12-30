#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks {

struct AbilityEffectContext;
struct AbilityEffectTemplate;

namespace detail {
class EffectSpecState;
} // namespace detail

// 규칙과 직접 짠 계산이 함께 보는, 효과 적용 하나의 값이다(Docs/Design/Abilities 5.1·5.5절). 부르는
// 동안만 쓴다. EffectRuleContext와 EffectCalculationContext로 받는다.
class ROCKS_ABILITIES_API EffectSpecView {
public:
    EffectSpecView(const EffectSpecView&) = delete;
    EffectSpecView& operator=(const EffectSpecView&) = delete;

    // 이번 적용의 사본이다. 에셋을 고쳐 다시 읽은 효과가 쌓였으면 규칙이 들어 있던 사본과 다르다.
    const AbilityEffectTemplate& Data() const noexcept;
    const AbilityEffectContext& Context() const noexcept;
    float Level() const noexcept;
    uint32 StackCount() const noexcept;

    // 원본의 태그다. 원본 Actor, 효과 자신, 이번 적용에만 더한 태그를 합친 것이다.
    const tags::TagIdSet& SourceTags() const noexcept;

    // 쓰는 쪽이 넣은 값이다. 넣지 않았으면 비었다.
    Optional<float> CallerValue(tags::TagId tag) const noexcept;
    Optional<float> CallerValue(Name name) const noexcept;

protected:
    explicit EffectSpecView(const detail::EffectSpecState& spec) noexcept : spec_(spec) {
    }

    ~EffectSpecView() = default;

    const detail::EffectSpecState& spec_;
};

} // namespace rocks
