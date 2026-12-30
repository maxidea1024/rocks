#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>

namespace rocks {

// World 객체를 가리키는 편집·기록용 값이다(Docs/Design/WorldEditing.ko.md 2.5절 — 전체 계획 22.1절
// 편집 명령의 대상, Transaction 구조 기록, Strata 선택 집합). entity는 Actor의 Entity
// ID이거나(Level 문맥이 없는 값) 같은 Level 안 원래 값(entityGuid — 저장 참조의 범위 규칙,
// WE-D19)이고, subPath는 Actor 아래 객체 경로(Outer 사슬 이름을 '.'로 이은 것 — 비면 Actor 자신)다.
// 저장되는 리플렉션 형식은 같은 값의 SoftEntityId다(WE-D10).
//
// 사용 예:
//   auto ref = world.MakeEntityRef(allocator, component);
//   if (!ref) { return ref.Error(); }
//   const ObjectHandle again = world.Resolve(ref.Value());   // 상주하지 않으면 null handle
struct EntityRef {
    explicit EntityRef(Allocator& allocator) noexcept : subPath(allocator) {
    }

    Guid entity;
    String subPath;
};

} // namespace rocks
