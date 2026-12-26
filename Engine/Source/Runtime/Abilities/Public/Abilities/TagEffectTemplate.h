#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Tags/TagId.h>

namespace rocks {

// TagEffectEntry의 실행 값이다(Docs/Design/Abilities 5.7절).
struct TagEffectTemplate {
    // 한쪽 태그와 그것이 더 많을 때 거는 효과다.
    struct Side {
        // 한도가 없다.
        static constexpr uint32 NoLimit = NumericLimits<uint32>::Max();

        explicit Side(Allocator& allocator) noexcept : effects(allocator) {
        }

        // 비었으면 수는 언제나 0이다.
        tags::TagId tag{};
        uint32 countLimit = NoLimit;
        // 같은 AbilityTemplateSet 안의 번호다.
        Array<uint32> effects;
    };

    explicit TagEffectTemplate(Allocator& allocator) noexcept
        : positive(allocator), opposing(allocator) {
    }

    Side positive;
    Side opposing;
};

} // namespace rocks
