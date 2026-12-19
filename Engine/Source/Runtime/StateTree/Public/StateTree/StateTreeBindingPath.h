#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeBindingSegment.h>

namespace rocks {

// property binding 경로다(UE FPropertyBindingPath — Docs/Design/StateTree 7.4절): binding 소스·대상
// struct id(노드 id·문맥 data id)와 그 struct 안 경로. 빈 세그먼트는 struct 통째다(소스만 받는다).
//
// 사용 예:
//   StateTreeBindingPath path(allocator);
//   path.structId = task.id;
//   if (!path.segments.TryPushBack(segment)) { ... }
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeBindingPath {
    ROCKS_GENERATED_BODY()

    explicit StateTreeBindingPath(Allocator& allocator) noexcept : segments(allocator) {
    }

    // binding 소스·대상 id다(노드 id·문맥 data id — 매개변수 id는 SR2c).
    ROCKS_PROPERTY(Edit, Category = "Binding") Guid structId;
    // struct 안 경로다(위에서부터).
    ROCKS_PROPERTY(Edit, Category = "Binding") Array<StateTreeBindingSegment> segments;
};

} // namespace rocks
