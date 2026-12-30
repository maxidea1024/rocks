#pragma once

#include <Abilities/AbilityTemplateSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Tags/TagIdSet.h>

namespace rocks::detail {

// 살아 있는 변경을 준 효과의 적용 하나다. 그 효과의 변경들이 나눠 갖는다. 합산을 베껴 굳힌 값
// (snapshot)도 함께 갖고 있으므로, 효과가 끝난 뒤에도 태그 조건과 태그 필터를 볼 수 있다.
struct EffectContributionSource {
    EffectContributionSource(SharedPtr<const AbilityTemplateSet> set, tags::TagIdSet&& source,
                             tags::TagIdSet&& target) noexcept
        : effects(Move(set)), sourceTags(Move(source)), targetTags(Move(target)) {
    }

    // Contribution::modifier가 이 안을 가리킨다.
    SharedPtr<const AbilityTemplateSet> effects;
    // 적용할 때 잡은 원본과 대상의 태그다.
    tags::TagIdSet sourceTags;
    tags::TagIdSet targetTags;
};

} // namespace rocks::detail
