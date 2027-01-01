#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <World/Actor.h>
#include <World/SoftEntityId.h>

// 프리팹의 struct 배열 통째 되돌리기 시험 대상이다(Docs/Design/WholeValueRevert.ko.md 3.8절):
// 원소가 같은 프리팹의 다른 Actor를 SoftEntityId로 가리키고, InstancedStruct 안에서도 가리킨다.
namespace rocks::world_fixture {

ROCKS_STRUCT()
struct PrefabOverrideLink {
    ROCKS_GENERATED_BODY()

    explicit PrefabOverrideLink(Allocator& allocator) noexcept : target(allocator) {
    }

    ROCKS_PROPERTY() int32 weight = 1;
    ROCKS_PROPERTY() SoftEntityId target;
    // SoftEntityId를 담는다.
    ROCKS_PROPERTY() InstancedStruct<> payload;
};

ROCKS_CLASS()
class PrefabLinksActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabLinksActor(Allocator& allocator) noexcept : Actor(allocator), links(allocator) {
    }

    ROCKS_PROPERTY() int32 value = 0;
    ROCKS_PROPERTY(Notify) Array<PrefabOverrideLink> links;
};

} // namespace rocks::world_fixture
