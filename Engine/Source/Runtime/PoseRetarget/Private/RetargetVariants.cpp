#include "PoseRetargetLog.h"
#include "RecentList.h"
#include "RetargetTemplateBuilder.h"

#include <Core/Move.h>
#include <PoseRetarget/RetargetVariants.h>

namespace rocks {

namespace {

bool IsSameChoice(const Array<uint32>& left, const Array<uint32>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

RetargetVariants::RetargetVariants(ObjectRegistry& assets, ObjectHandle retarget,
                                   Allocator& allocator) noexcept
    : assets_(assets), retarget_(retarget), allocator_(allocator), cache_(allocator),
      variants_(allocator) {
}

Result<SharedPtr<const RetargetTemplate>>
RetargetVariants::Find(const ObjectAccessContext& access) noexcept {
    return FindWith(access, {});
}

Result<SharedPtr<const RetargetTemplate>>
RetargetVariants::Find(const ObjectAccessContext& access, Span<const Name> profiles) noexcept {
    return FindWith(access, {.usesDefaultProfiles = false, .profiles = profiles});
}

void RetargetVariants::Reset() noexcept {
    variants_.Clear();
    cache_.rigs.Clear();
    cache_.unknownProfiles.Clear();
    isChecked_ = false;
    warnedLimit_ = false;
}

Result<SharedPtr<const RetargetTemplate>>
RetargetVariants::FindWith(const ObjectAccessContext& access,
                           const RetargetBuildOptions& options) noexcept {
    using Found = Result<SharedPtr<const RetargetTemplate>>;
    RetargetTemplateBuilder builder(assets_, access, allocator_, retarget_, cache_);
    Array<uint32> active(allocator_);
    if (auto activated = builder.Activate(options, active); !activated) {
        return Found::Failure(activated.Error());
    }

    for (usize index = 0; index < variants_.Size(); ++index) {
        if (IsSameChoice(variants_[index].active, active)) {
            recent_list::MoveToEnd(variants_, index);
            return Found::Success(
                SharedPtr<const RetargetTemplate>(variants_[variants_.Size() - 1].made));
        }
    }

    auto made = builder.Build(active.View(), !isChecked_);
    // 메모리가 모자라면 잘못을 다 알리지 못했을 수 있다.
    isChecked_ = isChecked_ || made || made.Error() != ErrorCode::OutOfMemory;
    if (!made) {
        return made;
    }

    if (auto kept = Keep(Move(active), made.Value()); !kept) {
        return Found::Failure(kept.Error());
    }

    return made;
}

Result<void> RetargetVariants::Keep(Array<uint32> active,
                                    const SharedPtr<const RetargetTemplate>& made) noexcept {
    if (variants_.Size() == MaxKept) {
        if (!warnedLimit_) {
            warnedLimit_ = true;
            Log::Warning(LogPoseRetarget,
                         "Pose Retarget ({Asset}): more than {Limit} combinations of profiles are "
                         "in use, so the oldest ones are built again when they come back",
                         made->name.View(), MaxKept);
        }

        (void)variants_.TryRemoveAt(0);
    }

    return variants_.TryPushBack(Variant{Move(active), SharedPtr<const RetargetTemplate>(made)});
}

} // namespace rocks
