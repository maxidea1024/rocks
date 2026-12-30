#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class World;

} // namespace rocks

namespace rocks::editor::detail {

// 복제할 Actor 하나다.
struct DuplicateEntry {
    ObjectHandle actor{};
    // 함께 복제하는 묶음의 번호다(ActorDuplicateContext::TryAdd). 고른 Actor와 그 일부가 같다.
    uint32 root = 0;
};

// 복제할 Actor를 모두 모은다: sources가 받은 차례 그대로 앞에 있고, 그 일부(Actor::
// AppendDuplicateParts)와 일부의 일부가 뒤에 온다. sources에 이미 있는 일부는 더하지 않는다.
// World를 바꾸지 않는다.
//
// 오류: 같은 Actor가 둘이거나 둘의 일부이거나 자기의 일부임 InvalidArgument, 복제할 수 없는 Actor
// Unsupported(Warning 로그), CheckActorDuplicate와 AppendDuplicateParts의 오류, 할당 실패.
Result<void> CollectDuplicateEntries(Allocator& allocator, World& world,
                                     Span<const ObjectHandle> sources,
                                     Array<DuplicateEntry>& out) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
