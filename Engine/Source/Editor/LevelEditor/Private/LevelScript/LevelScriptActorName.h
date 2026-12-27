#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 화면에 보이는 Actor의 이름이다. 이름이 없으면 클래스의 짧은 이름이다(`Props.Door.Door`면
// `Door`). 오류: actor가 이 World의 Actor가
// 아니면 그 오류, 할당 실패.
//
// 사용 예:
//   String name(allocator);
//   auto read = ReadActorName(world, actor, name);
Result<void> ReadActorName(World& world, ObjectHandle actor, String& out) noexcept;

} // namespace rocks::editor
