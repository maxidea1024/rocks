#pragma once

#include <Abilities/AttributeKey.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// EffectCue의 실행 값이다(Docs/Design/Abilities 8.2절).
struct EffectCueTemplate {
    EffectCueTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : tags(dictionary, allocator) {
    }

    // 효과의 레벨을 0과 1 사이로 바꾼 것이다(UE FGameplayEffectCue::NormalizeLevel).
    float NormalizedLevel(float level) const noexcept {
        const float range = maxLevel - minLevel;
        return range > 0.0f ? math::Clamp((level - minLevel) / range, 0.0f, 1.0f) : 1.0f;
    }

    tags::TagIdSet tags;
    // 크기로 보낼 변경의 수치다. 비었으면 크기를 보내지 않는다.
    AttributeKey magnitude{};
    float minLevel = 0.0f;
    float maxLevel = 0.0f;
};

} // namespace rocks
