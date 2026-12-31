#include "FoliageSelectionGizmo.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Selection/FoliageSelectionStep.h"
#include "FoliageToolContext.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageEditDelta.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>

namespace rocks {

FoliageSelectionGizmo::~FoliageSelectionGizmo() {
    Cancel();
}

const FoliageSelectionExtent& FoliageSelectionGizmo::Extent() noexcept {
    if (isStale_ || measuredRevision_ != context_.selection->revision) {
        isStale_ = false;
        measuredRevision_ = context_.selection->revision;
        extent_ =
            MeasureFoliageSelection(context_.world, context_.selection->current, context_.types);
    }

    return extent_;
}

Optional<editor::EditorViewportGizmoFrame>
FoliageSelectionGizmo::Frame(editor::EditorViewportGizmoSpace space) noexcept {
    const FoliageSelectionExtent& extent = IsDragging() ? start_ : Extent();
    if (extent.count == 0) {
        return {};
    }

    editor::EditorViewportGizmoFrame frame;
    frame.origin = extent.Center();
    Quatd rotation = extent.rotation;
    if (IsDragging()) {
        frame.origin += shift_;
        rotation = turn_ * rotation;
    }

    if (space == editor::EditorViewportGizmoSpace::Local && extent.count == 1) {
        frame.axisX = rotation.GetAxisX();
        frame.axisY = rotation.GetAxisY();
        frame.axisZ = rotation.GetAxisZ();
    }

    return frame;
}

bool FoliageSelectionGizmo::Begin(editor::EditorViewportGizmoPart part,
                                  const editor::EditorViewportModifiers& modifiers) noexcept {
    (void)part;
    Cancel();
    start_ = Extent();
    shift_ = {};
    turn_ = Quatd::Identity();
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    if (auto listed = context_.selection->current.AppendPresent(context_.world, keys); !listed) {
        context_.Fail("moved", listed.Error());
        return false;
    }

    if (keys.IsEmpty() || !context_.BeginEdit(FoliageEditingTitle)) {
        return false;
    }

    auto edit = FoliageInstanceEdit::Begin(context_.world, context_.sink, keys.View());
    if (!edit) {
        context_.sink.End(false);
        context_.Fail("moved", edit.Error());
        return false;
    }

    const usize refused = edit.Value().RefusedByLevel();
    if (refused > 0) {
        context_.Notify(FoliageEditNoticeKind::ReadOnlyLevel, refused);
    }

    edit_.Emplace(Move(edit.Value()));
    if (edit_->Count() == 0) {
        Cancel();
        return false;
    }

    if (modifiers.alt) {
        if (auto copied = edit_->Duplicate(); !copied) {
            Cancel();
            context_.Fail("duplicated", copied.Error());
            return false;
        }
    }

    return true;
}

bool FoliageSelectionGizmo::Apply(const editor::EditorViewportGizmoDelta& delta) noexcept {
    if (!IsDragging()) {
        return false;
    }

    auto moved = edit_->Move(
        {.translation = delta.translation, .rotation = delta.rotation, .scale = delta.scale});
    isStale_ = true;
    if (!moved && moved.Error() == ErrorCode::InvalidArgument) {
        // 크기가 0을 지나는 걸음이다. 앞 걸음의 값으로 둔다.
        return true;
    }

    if (!moved) {
        context_.Fail("moved", moved.Error());
        return false;
    }

    shift_ = delta.translation;
    turn_ = delta.rotation;
    return true;
}

Result<bool> FoliageSelectionGizmo::Finish() noexcept {
    Array<FoliageKeyChange> changes(FoliageAllocator());
    auto finished = edit_->Finish(changes);
    if (!finished || !finished.Value()) {
        return finished;
    }

    // 칸을 넘었거나 복사했으면 새 번호를 고른다.
    auto next = context_.selection->current.Renamed(changes.View());
    auto selected = next ? FoliageSelectionStep::Change(context_.history, context_.selection,
                                                        Move(next.Value()))
                         : Result<void>::Failure(next.Error());
    return selected ? Result<bool>::Success(true) : Result<bool>::Failure(selected.Error());
}

void FoliageSelectionGizmo::End() noexcept {
    if (!IsDragging()) {
        return;
    }

    const auto finished = Finish();
    edit_.Reset();
    context_.sink.End(finished && finished.Value());
    isStale_ = true;
    if (!finished) {
        context_.Fail("moved", finished.Error());
    }
}

void FoliageSelectionGizmo::Cancel() noexcept {
    if (!IsDragging()) {
        return;
    }

    edit_->Cancel();
    edit_.Reset();
    context_.sink.End(false);
    isStale_ = true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
