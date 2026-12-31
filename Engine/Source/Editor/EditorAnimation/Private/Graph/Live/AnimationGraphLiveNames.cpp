#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveNames.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::editor {

Result<uint32> AnimationGraphLiveNames::Add(NamePool& pool, Name name) noexcept {
    // 이름은 자기 pool을 안다. 다른 pool의 이름은 같지 않으므로 표를 pool마다 나누지 않는다.
    for (usize index = 0; index < names_.Size(); ++index) {
        if (names_[index] == name) {
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    const auto acquired = pool.Acquire(name);
    if (!acquired) {
        return Result<uint32>::Failure(acquired.Error());
    }

    String text(allocator_);
    if (auto copied = text.TryAssign(acquired.Value().View()); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    if (auto reserved = names_.TryEnsureCapacity(names_.Size() + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto added = texts_.TryPushBack(Move(text)); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto added = names_.TryPushBack(name); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(names_.Size() - 1));
}

void AnimationGraphLiveNames::Clear() noexcept {
    names_.Clear();
    texts_.Clear();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
