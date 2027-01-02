#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigGoalDrag.h"

#include "../../EditorAnimationLog.h"
#include "../IkRigEdits.h"
#include "../IkRigSelection.h"
#include "../IkRigState.h"
#include "IkRigPreviewSolver.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>

namespace rocks::editor {

namespace ik_rig_goal_drag {

const IkRigGoalOffset* FindOffset(Span<const IkRigGoalOffset> offsets, Name goal) noexcept {
    for (const IkRigGoalOffset& offset : offsets) {
        if (offset.goal == goal) {
            return &offset;
        }
    }

    return nullptr;
}

} // namespace ik_rig_goal_drag

IkRigGoalDrag::IkRigGoalDrag(Allocator& allocator) noexcept
    : allocator_(allocator), starts_(allocator), shown_(allocator), kept_(allocator) {
}

IkRigGoalDrag::~IkRigGoalDrag() noexcept {
    Release();
}

void IkRigGoalDrag::Start(const StartArgs& args) noexcept {
    args_ = args;
}

void IkRigGoalDrag::SetPreview(IkRigPreviewSolver* solver,
                               EditorPreviewViewport* viewport) noexcept {
    DropAll();
    solver_ = solver;
    viewport_ = viewport;
}

void IkRigGoalDrag::Release() noexcept {
    SetPreview(nullptr, nullptr);
    args_ = {};
}

void IkRigGoalDrag::Update() noexcept {
    if (isSettling_) {
        // state가 에셋을 다시 읽은 뒤라 다음 풀기부터 적힌 값이 쓰인다.
        DropShown();
    }

    if (!kept_.IsEmpty() && args_.state->Revision() != keptRevision_) {
        DropAll();
    }

    (void)KeepsGoing();
}

bool IkRigGoalDrag::CanBegin() const noexcept {
    return args_.state != nullptr && !isActive_ && !isSettling_;
}

bool IkRigGoalDrag::Begin(Span<const Name> goals) noexcept {
    if (!CanBegin()) {
        return false;
    }

    const SharedPtr<const IkRigTemplate>& rig = args_.state->Template();
    starts_.Clear();
    for (const Name goal : goals) {
        const int32 index = rig ? rig->FindGoal(goal) : -1;
        if (index < 0) {
            continue;
        }

        const IkRigGoalPreview& preview = rig->Goals()[static_cast<usize>(index)].preview;
        IkRigGoalOffset offset;
        offset.goal = goal;
        offset.position = preview.positionOffset;
        offset.rotation = preview.rotationOffset;
        if (const IkRigGoalOffset* const kept = ik_rig_goal_drag::FindOffset(kept_.View(), goal);
            kept != nullptr) {
            offset = *kept;
        }

        if (auto added = starts_.TryPushBack(offset); !added) {
            Log::Warning(LogEditorAnimation, "The selected goals could not be grabbed ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    rigRevision_ = args_.state->Revision();
    selectionRevision_ = args_.state->Selection().Revision();
    isActive_ = !starts_.IsEmpty();
    return isActive_;
}

bool IkRigGoalDrag::IsInterrupted() const noexcept {
    return args_.state->Revision() != rigRevision_ ||
           args_.state->Selection().Revision() != selectionRevision_;
}

bool IkRigGoalDrag::KeepsGoing() noexcept {
    // 다른 쪽이 고친 것에 시작할 때의 값을 덮어쓰지 않는다.
    if (isActive_ && IsInterrupted()) {
        Cancel();
    }

    return isActive_;
}

Result<void> IkRigGoalDrag::Show(Span<const IkRigGoalOffset> offsets) noexcept {
    if (!KeepsGoing()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    // 자리를 먼저 마련하면 아래의 복사는 실패하지 않는다.
    Result<void> held = shown_.TryReserve(offsets.Size());
    held = held ? Hold(offsets) : Move(held);
    if (!held) {
        return held;
    }

    shown_.Clear();
    (void)shown_.TryAppend(offsets);
    Redraw();
    return held;
}

void IkRigGoalDrag::End(StringView title) noexcept {
    if (!KeepsGoing()) {
        return;
    }

    // 쓰는 동안의 알림이 이 끌기를 다시 끝내지 않게 먼저 닫는다.
    isActive_ = false;
    if (!args_.state->CanEdit()) {
        if (auto kept = KeepShown(); !kept) {
            Log::Warning(LogEditorAnimation, "The moved goals could not be kept ({Error})",
                         ErrorCodeName(kept.Error()));
        }

        DropShown();
        Redraw();
        return;
    }

    isSettling_ = !shown_.IsEmpty() && Write(shown_.View(), title).IsOk();
    if (!isSettling_) {
        DropShown();
    }

    Redraw();
}

void IkRigGoalDrag::Cancel() noexcept {
    if (isActive_) {
        isActive_ = false;
        DropShown();
        Redraw();
    }
}

void IkRigGoalDrag::DropAll() noexcept {
    const bool isShown = isActive_ || isSettling_ || !kept_.IsEmpty();
    isActive_ = false;
    kept_.Clear();
    DropShown();
    if (isShown) {
        Redraw();
    }
}

void IkRigGoalDrag::DropShown() noexcept {
    isSettling_ = false;
    shown_.Clear();
    // 남긴 값을 주지 못하면 에셋의 값을 보인다.
    if (solver_ != nullptr && (kept_.IsEmpty() || !Hold({}))) {
        solver_->ReleaseGoals();
    }
}

Result<void> IkRigGoalDrag::Hold(Span<const IkRigGoalOffset> offsets) noexcept {
    if (solver_ == nullptr) {
        return Result<void>::Success();
    }

    if (kept_.IsEmpty()) {
        return solver_->HoldGoals(offsets);
    }

    Array<IkRigGoalOffset> all(allocator_);
    Result<void> added = all.TryAppend(offsets);
    for (const IkRigGoalOffset& kept : kept_) {
        if (added && ik_rig_goal_drag::FindOffset(offsets, kept.goal) == nullptr) {
            added = all.TryPushBack(kept);
        }
    }

    return added ? solver_->HoldGoals(all.View()) : Move(added);
}

Result<void> IkRigGoalDrag::KeepShown() noexcept {
    Array<IkRigGoalOffset> all(allocator_);
    Result<void> added = all.TryAppend(shown_.View());
    for (const IkRigGoalOffset& kept : kept_) {
        if (added && ik_rig_goal_drag::FindOffset(shown_.View(), kept.goal) == nullptr) {
            added = all.TryPushBack(kept);
        }
    }

    if (added) {
        kept_ = Move(all);
        keptRevision_ = args_.state->Revision();
    }

    return added;
}

void IkRigGoalDrag::Redraw() noexcept {
    if (viewport_ != nullptr) {
        viewport_->View().RequestRedraw();
    }
}

const IkRigGoalOffset* IkRigGoalDrag::Find(Name goal) const noexcept {
    const IkRigGoalOffset* const shown = ik_rig_goal_drag::FindOffset(shown_.View(), goal);
    return shown != nullptr ? shown : ik_rig_goal_drag::FindOffset(kept_.View(), goal);
}

Result<void> IkRigGoalDrag::Write(Span<const IkRigGoalOffset> offsets, StringView title) noexcept {
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<Name> names(allocator_);
    for (const IkRigGoalOffset& offset : offsets) {
        if (auto added = names.TryPushBack(offset.goal); !added) {
            return added;
        }
    }

    return args_.edits->EditGoals(names.View(), title, [offsets](IkRigGoal& goal) noexcept {
        const IkRigGoalOffset* const offset = ik_rig_goal_drag::FindOffset(offsets, goal.name);
        IkRigGoalPreview& preview = goal.preview;
        // 제자리에 놓은 끌기는 기록을 남기지 않는다.
        const bool isChanged = offset != nullptr && (preview.positionOffset != offset->position ||
                                                     !(preview.rotationOffset == offset->rotation));
        if (isChanged) {
            preview.positionOffset = offset->position;
            preview.rotationOffset = offset->rotation;
        }

        return Result<bool>::Success(isChanged);
    });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
