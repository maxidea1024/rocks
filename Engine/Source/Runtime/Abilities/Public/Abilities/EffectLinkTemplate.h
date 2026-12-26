#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// EffectLink의 실행 값이다(Docs/Design/Abilities 3.4절).
struct EffectLinkTemplate {
    // stacksToRemove가 모두라는 뜻이다.
    static constexpr uint32 AllStacks = NumericLimits<uint32>::Max();

    EffectLinkTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : requiredSourceTags(dictionary, allocator) {
    }

    // 이 효과의 항목들 가운데서의 번호다. 겹치지 않는다. 함께 떨어질 효과를 항목마다 센다.
    uint32 number = 0;
    // 같은 AbilityTemplateSet 안의 번호다.
    uint32 effect = 0;
    tags::TagIdSet requiredSourceTags;
    bool endWithOwner = false;
    uint32 stacksToRemove = AllStacks;
};

} // namespace rocks
