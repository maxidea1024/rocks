#include "AnimationSlotEdits.h"

#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationSlotUseSearch.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_slot_edits {

StringView TitleOf(AnimationSlotEditKind kind) noexcept {
    switch (kind) {
    case AnimationSlotEditKind::AddGroup:
        return "Add Slot Group";
    case AnimationSlotEditKind::AddSlot:
        return "Add Slot";
    case AnimationSlotEditKind::RenameSlot:
        return "Rename Slot";
    case AnimationSlotEditKind::RemoveSlot:
        return "Delete Slot";
    case AnimationSlotEditKind::RemoveGroup:
        return "Delete Slot Group";
    case AnimationSlotEditKind::MoveSlot:
        return "Set Slot Group";
    }

    return "Edit Slots";
}

bool AreSame(const AnimationSlotGroupDraft& left, const AnimationSlotGroupDraft& right) noexcept {
    const Span<const AnimationSlotGroup> before = left.Groups();
    const Span<const AnimationSlotGroup> after = right.Groups();
    if (before.Size() != after.Size()) {
        return false;
    }

    for (usize group = 0; group < before.Size(); ++group) {
        if (!(before[group].name == after[group].name) ||
            before[group].slots.Size() != after[group].slots.Size()) {
            return false;
        }

        for (usize slot = 0; slot < before[group].slots.Size(); ++slot) {
            if (!(before[group].slots[slot] == after[group].slots[slot])) {
                return false;
            }
        }
    }

    return true;
}

} // namespace animation_slot_edits

AnimationSlotEdits::AnimationSlotEdits(Allocator& allocator) noexcept
    : allocator_(allocator), sources_(allocator), draft_(allocator), outsideBefore_(allocator) {
}

void AnimationSlotEdits::Start(EditorPackageSet& packages, TransactionHistory& history) noexcept {
    packages_ = &packages;
    history_ = &history;
}

void AnimationSlotEdits::Release() noexcept {
    SetSkeleton({});
    packages_ = nullptr;
    history_ = nullptr;
}

void AnimationSlotEdits::SetSkeleton(ObjectHandle skeleton) noexcept {
    if (skeleton_ == skeleton) {
        return;
    }

    skeleton_ = skeleton;
    // 다른 스켈레톤으로 바꾼 것은 슬롯이 없어진 것이 아니다.
    Reload(true);
    hasOutsideChange_ = false;
}

AssetId AnimationSlotEdits::SkeletonAsset() const noexcept {
    if (packages_ == nullptr || skeleton_.IsNull()) {
        return {};
    }

    const auto id = AssetOfObject(*packages_, skeleton_);
    return id ? id.Value() : AssetId{};
}

uint64 AnimationSlotEdits::Revision() noexcept {
    if (packages_ != nullptr && !skeleton_.IsNull() && sources_.HaveChanged(*packages_)) {
        Reload(false);
    }

    return revision_;
}

bool AnimationSlotEdits::CanEdit() const noexcept {
    // 읽지 못한 초안을 쓰면 스켈레톤의 슬롯이 지워진다.
    return hasRead_ && history_ != nullptr && IsWritableObject(*packages_, skeleton_);
}

bool AnimationSlotEdits::IsDirty() const noexcept {
    const AssetId id = SkeletonAsset();
    const EditorPackageInfo* const info = id.IsNull() ? nullptr : packages_->Find(id);
    return info != nullptr && info->dirty;
}

Result<void> AnimationSlotEdits::Read(AnimationSlotGroupDraft& out) noexcept {
    NamePool* const names = packages_->Registry().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ReadObject<rocks::Skeleton>(packages_->Registry(), packages_->Access(), skeleton_,
                                       [&](const rocks::Skeleton& value) noexcept {
                                           return out.Read(value.slotGroups.View(), *names);
                                       });
}

void AnimationSlotEdits::Reload(bool isOwnEdit) noexcept {
    ++revision_;
    sources_.Clear();
    AnimationSlotGroupDraft next(allocator_);
    if (packages_ == nullptr || skeleton_.IsNull()) {
        draft_ = Move(next);
        hasRead_ = false;
        return;
    }

    auto read = sources_.Add(*packages_, skeleton_);
    read = read ? Read(next) : Move(read);
    if (!read) {
        Log::Warning(LogEditorAnimation, "The slots of a skeleton could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        // 잠시 읽을 수 없었던 것이면 다음에 다시 읽는다.
        if (read.Error() == ErrorCode::Busy) {
            sources_.Clear();
        }
    }

    // 여러 번 바뀌었으면 처음의 것과 견준다.
    if (!isOwnEdit && hasRead_ && read && !hasOutsideChange_) {
        outsideBefore_ = Move(draft_);
        hasOutsideChange_ = true;
    }

    draft_ = Move(next);
    hasRead_ = read.IsOk();
}

Result<void> AnimationSlotEdits::Check(const AnimationSlotEdit& edit,
                                       AnimationSlotUses& uses) noexcept {
    (void)Revision();
    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    AnimationSlotGroupDraft next(allocator_);
    auto done = next.CopyFrom(draft_);
    done = done ? edit.Apply(next) : Move(done);
    return done ? FindAnimationSlotUses(*packages_, skeleton_, draft_, next, uses) : Move(done);
}

Result<void> AnimationSlotEdits::Edit(const AnimationSlotEdit& edit) noexcept {
    using namespace animation_slot_edits;
    (void)Revision();
    if (!CanEdit()) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    AnimationSlotGroupDraft next(allocator_);
    auto done = next.CopyFrom(draft_);
    done = done ? edit.Apply(next) : Move(done);
    if (!done || AreSame(draft_, next)) {
        return done;
    }

    const auto write = RecordedWrite::CreateLambda([&]() noexcept {
        return WriteObject<rocks::Skeleton>(
            packages_->Registry(), packages_->Access(), skeleton_,
            [&](rocks::Skeleton& value) noexcept { return next.CopyTo(value.slotGroups); });
    });
    done = EditRecorded(*history_, *packages_, TitleOf(edit.kind),
                        Span<const ObjectHandle>(&skeleton_, 1), write);
    if (done) {
        // 부른 쪽이 바로 새 값을 본다.
        Reload(true);
    }

    return done;
}

void AnimationSlotEdits::ForgetOutsideChange() noexcept {
    (void)Revision();
    hasOutsideChange_ = false;
}

Result<bool> AnimationSlotEdits::TakeOutsideLoss(AnimationSlotUses& uses) noexcept {
    if (!hasOutsideChange_) {
        return Result<bool>::Success(false);
    }

    hasOutsideChange_ = false;
    if (!hasRead_) {
        return Result<bool>::Success(false);
    }

    if (auto found = FindAnimationSlotUses(*packages_, skeleton_, outsideBefore_, draft_, uses);
        !found) {
        return Result<bool>::Failure(found.Error());
    }

    for (const AnimationSlotChange& change : uses.changes) {
        if (change.isLost) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::editor
