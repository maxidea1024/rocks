#include "LevelViewportGizmo.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "../Selection/LevelDuplication.h"
#include "../Selection/LevelDuplicationNotice.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <World/World.h>

// 레벨 viewport gizmo의 복제 끌기다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.6절 — UE
// EditorTRSGizmo의 Duplicate and Transform과 Drop Duplicate).
namespace rocks::editor {

namespace {

// 끄는 중에 사본을 남긴 뒤의 기록 제목이다(UE).
constexpr StringView DropDuplicateTitle = "Drop Duplicate";

} // namespace

bool LevelViewportGizmo::ReadDuplicateActors(Array<ObjectHandle>& actors) const noexcept {
    // 복제를 스스로 하거나 막는 모드에서는 끌어 복제하지 않는다.
    const EditorMode* mode = ActiveMode();
    if (mode != nullptr &&
        mode->EditCommandState(EditorModeEdit::Duplicate) != EditorModeEditState::Skip) {
        return false;
    }

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    if (!LevelDuplication::CanRun(target)) {
        return false;
    }

    ActorDuplicatePlan plan(allocator_);
    auto read = LevelDuplication::SelectedActors(target, actors);
    if (read) {
        read = PlanActorDuplicate(*target.world, actors.View(), plan);
    }

    if (!read) {
        Log::Warning(LogLevelEditor, "The gizmo could not list the actors to duplicate ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    // 일부만 사본이면 원래 것과 섞여 움직인다(STD442).
    if (!plan.refused.IsEmpty()) {
        return false;
    }

    actors = Move(plan.actors);
    return !actors.IsEmpty();
}

bool LevelViewportGizmo::DuplicateForDrag() noexcept {
    Array<ObjectHandle> actors(allocator_);
    if (listened_ == nullptr || !ReadDuplicateActors(actors)) {
        Log::Warning(LogLevelEditor,
                     "The gizmo stopped the drag: the selection can no longer be duplicated");
        return false;
    }

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    CommandHeader header;
    header.document = listened_->Id();
    header.transactionId = transaction_;
    Array<ObjectHandle> copies(allocator_);
    const CommandResult made =
        target.structure->DuplicateActors(header, actors.View(), {}, true, copies);
    NotifyDuplication(notifications_, allocator_, *target.world, made, {});
    if (!made.IsSuccess()) {
        return false;
    }

    // 사본은 원래 것과 같은 자리라 끌기의 틀과 중심은 그대로다.
    if (!CollectTargets()) {
        Log::Warning(LogLevelEditor, "The gizmo cannot move the duplicated actors");
        return false;
    }

    // 제자리로 돌아와 놓아도 사본은 남는다.
    written_ = true;
    return true;
}

void LevelViewportGizmo::DropDuplicate() noexcept {
    Array<ObjectHandle> actors(allocator_);
    if (dragTarget_ != nullptr || listened_ == nullptr || !written_ || failed_ ||
        EditorViewportGizmoModeOf(drag_.Part()) != EditorViewportGizmoMode::Translate ||
        !ReadDuplicateActors(actors)) {
        return;
    }

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    CommandHeader header;
    header.document = listened_->Id();
    header.transactionId = transaction_;
    const CommandResult ended = target.commands->EndTransaction(header);
    if (!ended.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The gizmo could not close its edit to drop a duplicate ({Status}, {Issue})",
                     CommandStatusName(ended.status), CommandIssueName(ended.issue));
        return;
    }

    transaction_ = 0;
    header.transactionId = 0;
    const CommandResult begun = target.commands->BeginTransaction(header, DropDuplicateTitle);
    if (!begun.IsSuccess()) {
        // 앞의 움직임은 이미 기록됐다. 기록 없이 더 움직이지 않는다.
        Log::Warning(LogLevelEditor, "The gizmo could not continue the drag ({Status}, {Issue})",
                     CommandStatusName(begun.status), CommandIssueName(begun.issue));
        failed_ = true;
        return;
    }

    // written_는 참인 채다: 제자리로 돌아온 걸음도 기록하고, 바뀐 것이 없는 기록은 닫을 때 버린다.
    transaction_ = begun.transactionId;
    header.transactionId = transaction_;
    Array<ObjectHandle> copies(allocator_);
    const CommandResult made =
        target.structure->DuplicateActors(header, actors.View(), {}, false, copies);
    NotifyDuplication(notifications_, allocator_, *target.world, made, {});
}

} // namespace rocks::editor
