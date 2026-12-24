#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>

// 프로그램 노드 키 테이블 검사다(Docs/Design/AudioSystem 3.60b절). 키가 같은 노드가 둘이면 재생 중
// 교체에서 새 노드 둘이 옛 노드 하나의 링·디코더를 함께 쥔다. 빌더와 형식 읽기가 이 검사로 막는다.
namespace rocks::soundgraph {

// 0이 아닌 같은 키를 가진 두 번째 노드의 번호다(없으면 NoSoundSlot). 오류: 할당 실패.
Result<uint32> FindDuplicateNodeKey(Span<const Guid> keys, Allocator& allocator) noexcept;

} // namespace rocks::soundgraph
