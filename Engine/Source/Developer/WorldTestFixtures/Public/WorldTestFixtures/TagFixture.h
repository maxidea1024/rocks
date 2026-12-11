#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks::world_fixture {

// 계층 태그 저장 값 fixture다(Docs/Design/TagDictionary.ko.md 11.3절 TD2b — 다른 모듈(Tags)의
// 리플렉션 struct Tag·TagSet 필드가 Level 그래프 저장·로드를 왕복한다).
ROCKS_CLASS()
class TaggedActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TaggedActor(Allocator& allocator) noexcept : Actor(allocator), traits(allocator) {
    }

    ROCKS_PROPERTY() tags::Tag team;
    ROCKS_PROPERTY() tags::TagSet traits;
};

} // namespace rocks::world_fixture
