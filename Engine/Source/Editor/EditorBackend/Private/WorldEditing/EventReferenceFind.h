#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RootNodes.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// doomed(handle 순) 밖의 객체 가운데 저장하는 이벤트를 doomed의 객체에 연결한 첫 객체다. 없으면
// null이다. 이벤트 연결은 값 기록에 들지 않아 옮길 수 없으므로 prefab을 만들기 전에 본다. World를
// 바꾸지 않는다. 오류: 타입 조회와 연결 읽기의 오류, 할당 실패.
Result<ObjectHandle> FindEventInto(World& world, Span<const RootNode> doomed,
                                   Allocator& allocator) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
