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
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <World/World.h>

// 레벨 viewport gizmo의 복제 끌기다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.6절 — UE
// EditorTRSGizmo의 Duplicate and Transform과 Drop Duplicate).
namespace rocks::editor {

namespace {

// 끄는 중에 사본을 남긴 뒤의 기록 제목이다(UE).
constexpr StringView DropDuplicateTitle = "Drop Duplicate";

} // namespace

bool LevelViewportGizmo::ReadDuplicateSources(DuplicateSources& sources) const noexcept {
    // 새 창의 Tryout 중에도 이 viewport는 편집 World를 보인다. Ctrl+D와 같이 하지 않는다.
    if (tryout_ != nullptr && tryout_->IsTryoutInProgress()) {
        return false;
    }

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

    LevelSelectionView selected(allocator_);
    ActorDuplicatePlan plan(allocator_);
    auto read = selected.Read(*target.world, target.document->Selection().Elements());
    // 컴포넌트를 골랐을 때 고른 Actor는 주인이다. CanRun이 컴포넌트를 모두 봤다.
    sources.components = !selected.Components().IsEmpty();
    if (read && sources.components) {
        read = sources.objects.TryAppend(selected.Components());
    } else if (read) {
        read = PlanActorDuplicate(*target.world, selected.Actors(), plan);
    }

    if (!read) {
        Log::Warning(LogLevelEditor, "The gizmo could not list the objects to duplicate ({Error})",
                     ErrorCodeName(read.Error()));
        return false;
    }

    // 일부만 사본이면 원래 것과 섞여 움직인다(STD442).
    if (!plan.refused.IsEmpty()) {
        return false;
    }

    // 끌기는 사본의 루트를 옮긴다. 인스턴스를 그렇게 옮기면 자리가 override가 된다.
    if (plan.hasInstances) {
        return false;
    }

    if (!sources.components) {
        sources.objects = Move(plan.actors);
    }

    return !sources.objects.IsEmpty();
}

bool LevelViewportGizmo::RunDuplicate(const CommandHeader& header, const DuplicateSources& sources,
                                      bool select) noexcept {
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    Array<ObjectHandle> copies(allocator_);
    const CommandResult made =
        sources.components
            ? target.structure->DuplicateComponents(header, sources.objects.View(), select, copies)
            : target.structure->DuplicateActors(header, sources.objects.View(), {}, select, copies);
    NotifyDuplication(notifications_, allocator_, *target.world, made, {});
    return made.IsSuccess();
}

bool LevelViewportGizmo::DuplicateForDrag() noexcept {
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    if (listened_ == nullptr || target.world == nullptr) {
        Log::Warning(LogLevelEditor, "The gizmo stopped the drag: the level was closed");
        return false;
    }

    // 명령이 거부한 것이 아니라서 결과를 만들어 알린다.
    CommandResult stopped;
    stopped.status = CommandStatus::Failed;
    DuplicateSources sources(allocator_);
    if (!ReadDuplicateSources(sources)) {
        Log::Warning(LogLevelEditor,
                     "The gizmo stopped the drag: the selection can no longer be duplicated");
        NotifyDuplication(notifications_, allocator_, *target.world, stopped, {});
        return false;
    }

    CommandHeader header;
    header.document = listened_->Id();
    header.transactionId = transaction_;
    if (!RunDuplicate(header, sources, true)) {
        return false;
    }

    // 사본은 원래 것과 같은 자리라 끌기의 틀과 중심은 그대로다.
    if (!CollectTargets()) {
        Log::Warning(LogLevelEditor, "The gizmo cannot move the duplicated objects");
        NotifyDuplication(notifications_, allocator_, *target.world, stopped, {});
        return false;
    }

    // 제자리로 돌아와 놓아도 사본은 남는다.
    written_ = true;
    return true;
}

void LevelViewportGizmo::DropDuplicate() noexcept {
    const OutlinerEditTarget target = MakeOutlinerLevelTarget(allocator_, worldSource_);
    if (dragTarget_ != nullptr || listened_ == nullptr || target.world == nullptr || !written_ ||
        failed_ || EditorViewportGizmoModeOf(drag_.Part()) != EditorViewportGizmoMode::Translate) {
        return;
    }

    // 앞 걸음이 쓴 자리를 world 변환에 반영한다. 사본은 원래 것의 world 변환을 읽을 수 있다.
    target.world->FlushDeferredEditEffects();
    DuplicateSources sources(allocator_);
    if (!ReadDuplicateSources(sources)) {
        return;
    }

    // 끌리는 것 아래에 붙는 사본은 남긴 자리에 서지 않는다.
    if (sources.components &&
        !LevelDuplication::CopiesStayPut(*target.world, sources.objects.View())) {
        return;
    }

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
    (void)RunDuplicate(header, sources, false);
}

} // namespace rocks::editor
