#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// actor의 컴포넌트와, 그 컴포넌트가 만든 자식 Actor의 컴포넌트를 모두 out 끝에 더한다(UE
// GetComponents의 bIncludeFromChildActors). 자식은 고를 수 없고 부모의 일부로 보이므로, 고른
// Actor가 화면에서 차지하는 것을 모을 때 쓴다. 자기 컴포넌트가 먼저(추가 순서)고 자식의 것이 뒤다.
// 파괴 대기 컴포넌트도 담긴다.
//
// 오류: 이 World의 Actor가 아니면 World::GetComponents의 오류, 할당 실패. 실패하면 out은 그대로다.
//
// 사용 예:
//   Array<ObjectHandle> parts(allocator);
//   if (auto listed = AppendShownComponents(world, actor, parts); !listed) { return listed; }
ROCKS_EDITORBACKEND_API Result<void> AppendShownComponents(World& world, ObjectHandle actor,
                                                           Array<ObjectHandle>& out) noexcept;

} // namespace rocks::editor
