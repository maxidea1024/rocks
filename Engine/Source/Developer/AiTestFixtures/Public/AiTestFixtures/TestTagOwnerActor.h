#pragma once

#include <Meta/Annotations.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagIdSet.h>
#include <World/Actor.h>

namespace rocks::ai_fixture {

// 태그를 가진 시험 Actor다(Docs/Design/AiRuntime 8.23절 — CheckGameplayTagsOnActor 시험). 시험이
// 쥔 TagIdSet을 가리킨다(집합은 이 Actor보다 오래 살아야 한다). null이면 태그가 없다.
ROCKS_CLASS()
class TestTagOwnerActor final : public Actor, public tags::ITagOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTagOwnerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    const tags::TagIdSet* OwnedTags() const noexcept override {
        return ownedTags_;
    }

    void SetOwnedTags(const tags::TagIdSet* tags) noexcept {
        ownedTags_ = tags;
    }

private:
    ROCKS_NATIVE() const tags::TagIdSet* ownedTags_ = nullptr;
};

} // namespace rocks::ai_fixture
