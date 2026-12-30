#pragma once

#include <Meta/Annotations.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagIdSet.h>
#include <World/Component.h>

namespace rocks::ai_fixture {

// 태그를 가진 시험 컴포넌트다(Docs/Design/Abilities 2.7절 — 태그가 Actor가 아니라 거기 붙은
// 컴포넌트에 있을 때의 시험). 시험이 쥔 TagIdSet을 가리킨다(집합은 이 컴포넌트보다 오래 살아야
// 한다). null이면 태그가 없다.
ROCKS_CLASS()
class TestTagOwnerComponent final : public Component, public tags::ITagOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTagOwnerComponent(Allocator& allocator) noexcept : Component(allocator) {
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
