#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Tags/TagId.h>

namespace rocks {

// 능력이 거절하며 말하는 까닭들이다(UE OptionalRelevantTags — Docs/Design/Abilities 6.4절). 시작
// 실패의 알림에 실린다. 화면이 "탄약이 없습니다"를 고르는 자리다.
//
// 사용 예: Ability를 본다.
class ROCKS_ABILITIES_API AbilityActivationReasons {
public:
    explicit AbilityActivationReasons(Allocator& allocator) noexcept : tags_(allocator) {
    }

    // World의 태그 사전에 있는 태그를 더한다. 빈 태그는 넣지 않는다. 오류: 할당 실패.
    Result<void> Add(tags::TagId tag) noexcept;

    Span<const tags::TagId> Tags() const noexcept {
        return tags_.View();
    }

private:
    Array<tags::TagId> tags_;
};

} // namespace rocks
