#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonBonePose.h"

#include "../EditorMeshLog.h"
#include "../MeshNotice.h"
#include "BoneOffsetMath.h"
#include "SkeletonBonePoseStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace skeleton_bone_pose_file {

namespace {

constexpr TextLiteral EditFailedText =
    Loc("SkeletalMeshEditor.BonePose.EditFailed", "The pose of the bones could not be changed.");
// UE FSkeletonTreeCommands의 제목이다.
constexpr StringView ResetTitle = "Reset Bone Transforms";
constexpr StringView ResetAllTitle = "Reset All Bone Transforms";

Span<const PreviewBoneOffset> ViewOf(const BoneOffsetList& list) noexcept {
    return list ? list->View() : Span<const PreviewBoneOffset>();
}

const PreviewBoneOffset* FindIn(Span<const PreviewBoneOffset> offsets, Name bone) noexcept {
    for (const PreviewBoneOffset& offset : offsets) {
        if (offset.bone == bone) {
            return &offset;
        }
    }

    return nullptr;
}

// 차례와 관계없이 같은 자세인지다. 같은 본은 한 번만 있다.
bool IsSamePose(Span<const PreviewBoneOffset> a, Span<const PreviewBoneOffset> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (const PreviewBoneOffset& offset : a) {
        const PreviewBoneOffset* const other = FindIn(b, offset.bone);
        if (other == nullptr || offset.offset.translation != other->offset.translation ||
            offset.offset.rotation != other->offset.rotation ||
            offset.offset.scale != other->offset.scale) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace skeleton_bone_pose_file

using namespace skeleton_bone_pose_file;

SkeletonBonePose::SkeletonBonePose(Allocator& allocator) noexcept
    : allocator_(allocator), changed_(allocator) {
}

SkeletonBonePose::~SkeletonBonePose() noexcept = default;

Result<void> SkeletonBonePose::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.document != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    return Result<void>::Success();
}

void SkeletonBonePose::Release() noexcept {
    CancelPreview();
    args_ = {};
}

Span<const PreviewBoneOffset> SkeletonBonePose::Offsets() const noexcept {
    return ViewOf(shown_);
}

Span<const PreviewBoneOffset> SkeletonBonePose::CommittedOffsets() const noexcept {
    return ViewOf(committed_);
}

Transform SkeletonBonePose::Find(Name bone) const noexcept {
    const PreviewBoneOffset* const found = FindIn(Offsets(), bone);
    return found != nullptr ? found->offset : Transform();
}

// ---- 바꾸기 ----

void SkeletonBonePose::Show(const BoneOffsetList& offsets) noexcept {
    shown_ = offsets;
    ++revision_;
    changed_.Broadcast();
}

void SkeletonBonePose::Apply(const BoneOffsetList& offsets) noexcept {
    // 놓은 뒤에도 기록이 남아 있을 수 있다.
    if (args_.document == nullptr) {
        return;
    }

    committed_ = offsets;
    previewing_ = false;
    Show(offsets);
}

Result<void> SkeletonBonePose::Preview(Span<const PreviewBoneOffset> changes) noexcept {
    if (args_.document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto next = SharedPtr<Array<PreviewBoneOffset>>::TryMake(allocator_, allocator_);
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    Array<PreviewBoneOffset>& offsets = *next.Value();
    const Span<const PreviewBoneOffset> before = CommittedOffsets();
    Result<void> made = offsets.TryReserve(before.Size() + changes.Size());
    if (made) {
        made = offsets.TryAppend(before);
    }

    if (!made) {
        return made;
    }

    for (const PreviewBoneOffset& change : changes) {
        // 컴포넌트는 float으로 받고, 하나라도 담을 수 없으면 목록 전체를 받지 않는다.
        if (change.bone.IsNone() || !change.offset.IsValid() ||
            !change.offset.RoundToTransform3f().IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PreviewBoneOffset value = change;
        const bool identity = SnapOffset(value.offset);
        usize slot = 0;
        while (slot < offsets.Size() && offsets[slot].bone != value.bone) {
            ++slot;
        }

        if (slot == offsets.Size()) {
            if (!identity) {
                (void)offsets.TryPushBack(value);
            }
        } else if (!identity) {
            offsets[slot] = value;
        } else if (auto removed = offsets.TryRemoveAt(slot); !removed) {
            return removed;
        }
    }

    previewing_ = true;
    Show(BoneOffsetList(Move(next.Value())));
    return Result<void>::Success();
}

void SkeletonBonePose::CancelPreview() noexcept {
    if (previewing_) {
        previewing_ = false;
        Show(committed_);
    }
}

Result<void> SkeletonBonePose::Commit(StringView title) noexcept {
    if (!previewing_) {
        return Result<void>::Success();
    }

    if (IsSamePose(Offsets(), CommittedOffsets())) {
        CancelPreview();
        return Result<void>::Success();
    }

    const BoneOffsetList before = committed_;
    const BoneOffsetList after = shown_;
    auto recorded = Record(title, before, after);
    return recorded ? Move(recorded) : NotifyFailed(title, recorded.Error());
}

Result<void> SkeletonBonePose::Record(StringView title, const BoneOffsetList& before,
                                      const BoneOffsetList& after) noexcept {
    auto made = UniquePtr<SkeletonBonePoseStep>::TryMake(
        allocator_, WeakPtr<SkeletonBonePose>(WeakFromThis()), before, after);
    if (!made) {
        CancelPreview();
        return Result<void>::Failure(made.Error());
    }

    TransactionHistory& history = args_.document->History();
    auto begun = history.Begin(title);
    if (!begun) {
        CancelPreview();
        return Result<void>::Failure(begun.Error());
    }

    Result<void> recorded = history.ReserveStructural();
    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = step->Apply(false);
        if (recorded) {
            recorded = history.RecordStructural(step);
        }

        if (!recorded) {
            history.CancelReservation(1);
            (void)step->Apply(true);
        }
    } else {
        CancelPreview();
    }

    const auto ended = history.End(begun.Value());
    if (recorded && !ended) {
        // 자세는 이미 기록과 함께 바뀌었다.
        Log::Error(LogEditorMesh, "\"{Action}\" could not close its undo record: {Error}", title,
                   ErrorCodeName(ended.Error()));
    }

    return recorded;
}

Result<void> SkeletonBonePose::NotifyFailed(StringView title, ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "\"{Action}\" did not change the pose of the bones: {Error}", title,
                 ErrorCodeName(error));
    ShowMeshNotice(allocator_, args_.window, Text(EditFailedText));
    return Result<void>::Failure(error);
}

Result<void> SkeletonBonePose::Set(StringView title,
                                   Span<const PreviewBoneOffset> changes) noexcept {
    if (auto shown = Preview(changes); !shown) {
        CancelPreview();
        return NotifyFailed(title, shown.Error());
    }

    return Commit(title);
}

// ---- 빼기 ----

bool SkeletonBonePose::CanReset(Span<const SkeletonItemRef> items) const noexcept {
    if (args_.document == nullptr) {
        return false;
    }

    for (const SkeletonItemRef& item : items) {
        if (item.kind == SkeletonItemKind::Bone && FindIn(Offsets(), item.name) != nullptr) {
            return true;
        }
    }

    return false;
}

Result<void> SkeletonBonePose::Reset(Span<const SkeletonItemRef> items) noexcept {
    Array<PreviewBoneOffset> changes(allocator_);
    for (const SkeletonItemRef& item : items) {
        if (item.kind != SkeletonItemKind::Bone || FindIn(Offsets(), item.name) == nullptr) {
            continue;
        }

        if (auto added = changes.TryPushBack({.bone = item.name, .offset = Transform()}); !added) {
            return NotifyFailed(ResetTitle, added.Error());
        }
    }

    return changes.IsEmpty() ? Result<void>::Success() : Set(ResetTitle, changes.View());
}

bool SkeletonBonePose::CanResetAll() const noexcept {
    return args_.document != nullptr && !Offsets().IsEmpty();
}

Result<void> SkeletonBonePose::ResetAll() noexcept {
    if (!CanResetAll()) {
        return Result<void>::Success();
    }

    // 끄는 중이면 그 값도 함께 사라진다.
    CancelPreview();
    if (Offsets().IsEmpty()) {
        return Result<void>::Success();
    }

    previewing_ = true;
    Show(BoneOffsetList());
    return Commit(ResetAllTitle);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
