#pragma once

#include <Abilities/AttributeSet.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과의 기간에 곱하는 수치다(UE UAbilitySystemComponent의 OutgoingDuration·IncomingDuration —
// Docs/Design/Abilities 4.3절). 필요한 게임만 붙인다. 붙이지 않으면 1이다.
//
// 예: 기절 저항 30%는 incoming에 ×0.7을 건다. 그 변경의 원본 태그 조건을 기절 효과의 태그로 두면
// 기절에만 듣는다.
ROCKS_CLASS(DisplayName = "Effect Duration")
class ROCKS_ABILITIES_API EffectDurationSet : public AttributeSet {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectDurationSet(Allocator& allocator) noexcept : AttributeSet(allocator) {
    }

    ~EffectDurationSet() noexcept;

    // 이 컴포넌트가 남에게 거는 효과의 기간에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Effect Duration") AttributeValue outgoing { 1.0f, 1.0f };
    // 이 컴포넌트에 걸리는 효과의 기간에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Effect Duration") AttributeValue incoming { 1.0f, 1.0f };
};

} // namespace rocks
