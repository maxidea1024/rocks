#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

// 저장하는 태그 값이다(Docs/Design/TagDictionary.ko.md 6절, UE FGameplayTag·FGameplayTagContainer
// 대응). 실행 번호(TagId)는 사전마다 달라질 수 있으므로 저장 데이터에는 안정 id(Guid)를 둔다 —
// 이름을 바꿔도 데이터가 깨지지 않는다. 리플렉션 struct라 그래프·패키지 저장·복사·편집이 기존
// 경로 그대로다.
//
// 게임 코드는 실행 값(TagId·TagIdSet)으로 판정하고, 이 값은 적재·저장 경계에서 바꾼다
// (Tags/TagValues.h).
namespace rocks::tags {

// 태그 하나다. 빈 Guid는 없음이다.
ROCKS_STRUCT(Atomic)
struct Tag {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Tag") Guid id {};

    friend constexpr bool operator==(const Tag&, const Tag&) noexcept = default;
};

// 태그 목록이다(순서 무관, 중복은 실행 값으로 바꿀 때 하나가 된다).
ROCKS_STRUCT()
struct TagSet {
    ROCKS_GENERATED_BODY()

    explicit TagSet(Allocator& allocator) noexcept : tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Tags") Array<Tag> tags;
};

} // namespace rocks::tags
