#include "AbilityObjectKeeper.h"
#include "AbilityScriptValues.h"

#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

AbilityObjectKeeper::AbilityObjectKeeper(Allocator& allocator) noexcept
    : fresh_(allocator), older_(allocator), owned_(allocator) {
}

Result<void> AbilityObjectKeeper::Keep(const SharedPtr<AbilityObjectRecord>& record,
                                       ObjectHandle owner) noexcept {
    if (owner.IsNull()) {
        return fresh_.TryPushBack(SharedPtr<AbilityObjectRecord>(record));
    }

    return AbilityScriptValues::IsHere(record->world, owner)
               ? owned_.TryPushBack(Kept{record, owner})
               : Result<void>::Failure(ErrorCode::Destroyed);
}

void AbilityObjectKeeper::Step(World& world) noexcept {
    usize kept = 0;
    for (usize index = 0; index < owned_.Size(); ++index) {
        if (!AbilityScriptValues::IsHere(world, owned_[index].owner)) {
            continue;
        }

        if (kept != index) {
            owned_[kept] = Move(owned_[index]);
        }

        ++kept;
    }

    // 줄이기는 할당하지 않는다.
    (void)owned_.TryRemoveAt(kept, owned_.Size() - kept);
    // 단계에 들어가기 직전에 만든 것도 그 단계를 온전히 지난 뒤에 놓는다.
    older_.Clear();
    Array<SharedPtr<AbilityObjectRecord>> empty = Move(older_);
    older_ = Move(fresh_);
    fresh_ = Move(empty);
}

} // namespace rocks::detail
