#pragma once

#include <Core/Containers/Span.h>
#include <Meta/Annotations.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks::tags {

// 계층 태그를 가진 객체다(UE IGameplayTagAssetInterface — Docs/Design/TagDictionary.ko.md 5절,
// Docs/Design/AiRuntime 8.19절). World 객체(Actor·Component)가 구현하고, 쓰는 쪽은 ObjectHandle을
// 빌려 ObjectCast로 이 interface를 찾는다(behavior tree CheckGameplayTagsOnActor decorator 등).
//
// 사용 예(구현):
//   const tags::TagIdSet* OwnedTags() const noexcept override {
//       return &ownedTags_;
//   }
//
// 사용 예(판정):
//   if (const auto* owner = ObjectCast<tags::ITagOwner>(object)) {
//       const tags::TagId wanted[] = {stunned};
//       if (owner->HasAnyMatchingTags(Span<const tags::TagId>(wanted, 1))) { ... }
//   }
//
// 판정 셋은 virtual이다. 기본은 OwnedTags 집합의 Has(부모 포함 — owned `A.B`는 `A`와 맞는다)다.
// 집합 없이 태그를 계산하는 구현은 판정을 덮는다. 판정 번호는 같은 사전의 것이어야 한다(다른 사전
// 번호는 TagIdSet 계약 위반 Fatal).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_TAGS_API ITagOwner {
    ROCKS_GENERATED_BODY()

public:
    // 가진 태그다(UE GetOwnedGameplayTags). null은 태그 없음이다. 집합은 구현 객체가 쥐고 다음
    // 변경 전까지 유효하다(복사하지 않는다).
    virtual const TagIdSet* OwnedTags() const noexcept = 0;

    // tag 또는 그 하위 태그를 가졌는지다(UE HasMatchingGameplayTag). 무효 번호는 거짓이다.
    virtual bool HasMatchingTag(TagId tag) const noexcept {
        const TagIdSet* owned = OwnedTags();
        return owned != nullptr && owned->Has(tag);
    }

    // tags의 모든 원소가 HasMatchingTag인지다(UE HasAllMatchingGameplayTags — 빈 목록은 참).
    virtual bool HasAllMatchingTags(Span<const TagId> tags) const noexcept {
        for (const TagId tag : tags) {
            if (!HasMatchingTag(tag)) {
                return false;
            }
        }

        return true;
    }

    // tags의 한 원소라도 HasMatchingTag인지다(UE HasAnyMatchingGameplayTags — 빈 목록은 거짓).
    virtual bool HasAnyMatchingTags(Span<const TagId> tags) const noexcept {
        for (const TagId tag : tags) {
            if (HasMatchingTag(tag)) {
                return true;
            }
        }

        return false;
    }

protected:
    ~ITagOwner() = default;
};

} // namespace rocks::tags
