// Splines 도구가 고른 것의 undo 기록(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "TerrainSplineSelectionStep.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

// list의 handle을 바꾸고 끝난 것을 뺀다(순서 유지). 바꿨거나 뺐는지를 돌려준다.
bool RemapSelectedSplines(Array<ObjectHandle>& list,
                          const editor::ObjectRemapTable& table) noexcept {
    bool isChanged = false;
    usize kept = 0;
    for (usize index = 0; index < list.Size(); ++index) {
        const ObjectHandle mapped = table.Map(list[index]);
        isChanged = isChanged || mapped != list[index];
        if (!mapped.IsNull()) {
            list[kept++] = mapped;
        }
    }

    (void)list.TryResize(kept); // 줄이기는 실패하지 않는다
    return isChanged;
}

Result<void> AddSplineSelectionStep(editor::TransactionHistory& history,
                                    const SharedPtr<TerrainSplineSelection>& selection,
                                    const TerrainSplineSelection& next) noexcept {
    TerrainSplineSelection before;
    TerrainSplineSelection after;
    auto copied = before.TryCopyFrom(*selection);
    if (copied) {
        copied = after.TryCopyFrom(next);
    }

    if (!copied) {
        return copied;
    }

    auto made = UniquePtr<TerrainSplineSelectionStep>::TryMake(TerrainAllocator(), selection,
                                                               Move(before), Move(after));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    UniquePtr<editor::StructuralStep> step = Move(made.Value());
    auto recorded = history.RecordStructural(step);
    if (!recorded) {
        history.CancelReservation(1);
    }

    return recorded;
}

} // namespace

TerrainSplineSelectionStep::TerrainSplineSelectionStep(SharedPtr<TerrainSplineSelection> selection,
                                                       TerrainSplineSelection&& before,
                                                       TerrainSplineSelection&& after) noexcept
    : selection_(Move(selection)), before_(Move(before)), after_(Move(after)) {
}

Result<void> TerrainSplineSelectionStep::Change(editor::TransactionHistory& history,
                                                const SharedPtr<TerrainSplineSelection>& selection,
                                                TerrainSplineSelection&& next) noexcept {
    auto recorded = AddSplineSelectionStep(history, selection, next);
    if (!recorded) {
        Log::Error(LogTerrainEditor, "The terrain spline selection could not be recorded: {Error}",
                   ErrorCodeName(recorded.Error()));
        return recorded;
    }

    *selection = Move(next);
    return recorded;
}

Result<void> TerrainSplineSelectionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> TerrainSplineSelectionStep::Apply(bool toRedoSide) noexcept {
    changed_ = false;
    if (redoSide_ == toRedoSide) {
        return Result<void>::Success();
    }

    const TerrainSplineSelection& target = toRedoSide ? before_ : after_;
    const bool isChanging = !selection_->IsSame(target);
    if (isChanging) {
        if (auto copied = selection_->TryCopyFrom(target); !copied) {
            return copied;
        }
    }

    redoSide_ = toRedoSide;
    changed_ = isChanging;
    return Result<void>::Success();
}

usize TerrainSplineSelectionStep::AppendChanged(Array<ObjectHandle>& revived,
                                                Array<ObjectHandle>& removed) const noexcept {
    (void)revived;
    (void)removed;
    return changed_ ? 1 : 0;
}

bool TerrainSplineSelectionStep::Covers(ObjectHandle handle) const noexcept {
    (void)handle;
    return false;
}

Result<bool>
TerrainSplineSelectionStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    bool isChanged = false;
    for (TerrainSplineSelection* const side : {&before_, &after_}) {
        const bool hasChangedPoints = RemapSelectedSplines(side->points, table);
        const bool hasChangedSegments = RemapSelectedSplines(side->segments, table);
        isChanged = isChanged || hasChangedPoints || hasChangedSegments;
    }

    return Result<bool>::Success(isChanged);
}

usize TerrainSplineSelectionStep::SnapshotBytes() const noexcept {
    return (before_.points.Size() + before_.segments.Size() + after_.points.Size() +
            after_.segments.Size()) *
           sizeof(ObjectHandle);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
