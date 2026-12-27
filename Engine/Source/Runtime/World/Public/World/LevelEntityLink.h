#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Meta/Annotations.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectRefs.h>
#include <World/LevelExpandedReference.h>
#include <World/SoftEntityId.h>

namespace rocks {

// Level 본문 하나의 셀 사이 참조 행 수 한도다. Level::entityLinks_의 MaxElements와 같다.
inline constexpr uint32 MaxLevelEntityLinks = 65536;

// 본문의 weak 참조 자리가 같은 맵의 다른 본문(다른 스트리밍 셀·주 본문)에 있는 객체를 가리킨다는
// 기록이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절 e1-D4 — Sparks의 `@edit var Target:
// Door?`). 셀을 나눌 때 SplitLevelForCells가 만들고 본문의 그 자리는 null이다. 편입이 끝나면
// World::AdoptEntityLinks가 가져가 대상이 상주할 때마다 자리를 채운다.
//
// LevelExpandedReference와 모양은 같지만 뜻이 다르다: 저쪽은 편입할 때 풀고 버리며 못 풀면
// 오류이고, 이쪽은 가리키는 쪽 Level이 사는 동안 남고 못 풀면 null이다.
//
// - referrer: 참조 주체다(weak — 본문 인코딩이 노드 번호로 쓴다).
// - path: referrer 안 weak 자리의 경로다(최대 MaxPropertyPathSteps(17) 단계).
// - counts: 경로의 배열 단계마다 쿠킹한 원소 수다. 편입 때 달라졌으면(Awake가 배열을 고쳤으면) 그
//   index가 다른 원소일 수 있어 행을 버린다.
// - target: 대상이다(대상 Actor의 저장된 entityGuid와 Actor 아래 이름 사슬).
ROCKS_STRUCT()
struct LevelEntityLink {
    ROCKS_GENERATED_BODY()

    explicit LevelEntityLink(Allocator& allocator) noexcept
        : path(allocator), counts(allocator), target(allocator) {
    }

    ROCKS_PROPERTY() WeakObjectRef<Object> referrer;
    ROCKS_PROPERTY(MaxElements = 17) Array<LevelExpandedReferenceStep> path;
    ROCKS_PROPERTY(MaxElements = 17) Array<uint32> counts;
    ROCKS_PROPERTY() SoftEntityId target;
};

class World;

// 셀 사이 연결이 referrer의 path 자리에 대상을 쓰기 바로 앞에 묻는다(World::SetEntityLinkFilter).
// 거짓이면 쓰지 않고 연결을 버린다. 안에서 World를 바꾸지 않는다.
using EntityLinkFilter = bool (*)(void* owner, World& world, ObjectHandle referrer,
                                  Span<const PathStep> path) noexcept;

// referrer의 path 자리를 Entity target의 것으로 채울 연결을 남길지 묻는다
// (World::DropActorEntityLinks). 안에서 World를 바꾸지 않는다.
using EntityLinkKeeper = bool (*)(void* owner, World& world, ObjectHandle referrer,
                                  Span<const PathStep> path, const Guid& target) noexcept;

} // namespace rocks
