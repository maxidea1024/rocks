#include "RecentList.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetBindingSet.h>

namespace rocks {

RetargetBindingSet::RetargetBindingSet(Allocator& allocator) noexcept
    : allocator_(allocator), source_(allocator), target_(allocator), bindings_(allocator) {
}

Result<SharedPtr<const RetargetBinding>>
RetargetBindingSet::Find(const SharedPtr<const RetargetTemplate>& retarget,
                         const RetargetBindInput& input) noexcept {
    using Found = Result<SharedPtr<const RetargetBinding>>;
    ROCKS_ASSERT(retarget.Get() != nullptr);
    if (auto checked = CheckMeshes(input); !checked) {
        return Found::Failure(checked.Error());
    }

    for (usize index = 0; index < bindings_.Size(); ++index) {
        if (&bindings_[index]->Template() == retarget.Get()) {
            recent_list::MoveToEnd(bindings_, index);
            return Found::Success(
                SharedPtr<const RetargetBinding>(bindings_[bindings_.Size() - 1]));
        }
    }

    auto bound = BindRetarget(
        retarget, {.source = input.source, .target = input.target, .siblings = bindings_.View()},
        allocator_);
    if (!bound) {
        return bound;
    }

    if (bindings_.Size() == MaxKept) {
        (void)bindings_.TryRemoveAt(0);
    }

    if (auto added = bindings_.TryPushBack(bound.Value()); !added) {
        return Found::Failure(added.Error());
    }

    return bound;
}

void RetargetBindingSet::Reset() noexcept {
    bindings_.Clear();
}

Result<void> RetargetBindingSet::CheckMeshes(const RetargetBindInput& input) noexcept {
    if (!bindings_.IsEmpty()) {
        return source_.Matches(input.source) && target_.Matches(input.target)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = source_.Build(input.source); !built) {
        return built;
    }

    return target_.Build(input.target);
}

} // namespace rocks
