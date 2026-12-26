// Splines 도구의 편집 명령(복사, 자르기, 붙이기, 복제, 지우기)과 패널, Inspector의 단추
// (Docs/Design/Terrain 8.12.5절, 8.12.6절).
#include "TerrainEditMode.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditLayers/TerrainEditLayerEntry.h"
#include "../EditLayers/TerrainEditLayerList.h"
#include "../Panel/Spline/TerrainSplineSocketChoices.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "../Tools/Spline/TerrainSplineDeletion.h"
#include "../Tools/Spline/TerrainSplineEditing.h"
#include "TerrainEditNotice.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Object/NativeClass.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/EditLayers/TerrainSplineLayer.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorSplineMeshUpdate.h>
#include <TerrainEditor/TerrainEditorSplineUpdate.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineLayerIssue.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssue.h>
#include <UiCore/Element.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView SplineDeleteTitle = "Delete Terrain Splines";
constexpr StringView SplineCutTitle = "Cut Terrain Splines";
constexpr StringView SplinePasteTitle = "Paste Terrain Splines";
constexpr StringView SplineDuplicateTitle = "Duplicate Terrain Splines";
// 단추가 만드는 spline layer의 이름이다(UE).
constexpr StringView SplineLayerName = "Splines";
// 복제한 것을 옆으로 옮긴다(cm, UE).
constexpr Vec3d SplineDuplicateOffset(500.0, 500.0, 0.0);

void LogSplineDeletion(ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor,
               "The selected terrain splines could not be deleted; nothing was changed: {Error}",
               ErrorCodeName(error));
}

// 만들어 둔 메시가 옛것으로 남은 문제가 놓지 않은 메시보다 급하다. 문제가 없으면 비어 있다.
Optional<TerrainEditNotice> SplineMeshNotice(Span<const TerrainSplineMeshIssue> issues) noexcept {
    const TerrainSplineMeshIssue* worst = nullptr;
    for (const TerrainSplineMeshIssue& issue : issues) {
        if (worst == nullptr || worst->kind == TerrainSplineMeshIssueKind::FlatMesh) {
            worst = &issue;
        }
    }

    if (worst == nullptr) {
        return {};
    }

    const bool isStale = worst->kind != TerrainSplineMeshIssueKind::FlatMesh;
    return TerrainEditNotice{.kind = isStale ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
                             .message = TerrainSplineMeshIssueText(worst->kind)};
}

} // namespace

// 지우며 묻는 중인 일이다. 다음 물음도 처음 명령을 낸 요소 위에 띄운다.
struct TerrainEditMode::SplineQuestion {
    SplineQuestion(TerrainSplineEdit&& edit, TerrainSplineIndices&& chosen, StringView title,
                   WeakPtr<ui::Element>&& asker) noexcept
        : deletion(Move(edit), Move(chosen), title), from(Move(asker)) {
    }

    TerrainSplineDeletion deletion;
    WeakPtr<ui::Element> from;
};

// --- 고르기

void TerrainEditMode::FollowSplineKind(bool isChanged) noexcept {
    if (!isChanged || splines_->Selection().IsEmpty()) {
        return; // 비우기만 해서는 돌아가지 않는다(UE)
    }

    if (splines_->Selection().segments.IsEmpty()) {
        modes_.ReturnGizmoMode();
    } else {
        modes_.TakeGizmoMode(editor::EditorViewportGizmoMode::Scale); // 접선 손잡이가 보인다
    }
}

void TerrainEditMode::FinishSplineSelection() noexcept {
    // 먼저 보인다. 뒤의 맞추기는 바뀐 것이 없다고 보아 두 번 보내지 않는다.
    ShowPicked(true);
    FinishSplineCommand();
}

bool TerrainEditMode::CanSelectSplines() const noexcept {
    return kind_ == TerrainToolKind::Splines && modes_.CanEdit() && !IsChanging();
}

void TerrainEditMode::SelectAllSplines(bool isSegments) noexcept {
    if (!CanSelectSplines()) {
        return;
    }

    FollowSplineKind(isSegments ? splines_->SelectAllSegments() : splines_->SelectAllPoints());
    FinishSplineSelection();
}

const TerrainSplineSelection* TerrainEditMode::SelectedSplines() const noexcept {
    return kind_ == TerrainToolKind::Splines ? &splines_->Selection() : nullptr;
}

Result<void> TerrainEditMode::ReadSplineSockets(TerrainSplineSocketChoices& choices,
                                                Array<String>& out) const noexcept {
    return choices.Read(target_->GetWorld(), service_.SplineMeshes(), out);
}

bool TerrainEditMode::CanStepSplines(TerrainSplineStep step) const noexcept {
    return CanSelectSplines() && splines_->CanStep(step);
}

void TerrainEditMode::StepSplines(TerrainSplineStep step) noexcept {
    if (CanStepSplines(step)) {
        FollowSplineKind(splines_->Step(step));
        FinishSplineSelection();
    }
}

void TerrainEditMode::SelectConnectedSplines() noexcept {
    if (CanSelectSplines()) {
        FollowSplineKind(splines_->SelectConnectedKind());
        FinishSplineSelection();
    }
}

void TerrainEditMode::SwitchSplineKind() noexcept {
    if (CanSelectSplines()) {
        FollowSplineKind(splines_->SwitchKind());
        FinishSplineSelection();
    }
}

// --- 설정과 도구

TerrainSplineOptions TerrainEditMode::SplineOptions() const noexcept {
    return splines_ ? splines_->Options() : TerrainSplineOptions{};
}

void TerrainEditMode::SetSplineOptions(const TerrainSplineOptions& options) noexcept {
    splines_->Options() = options;
    modes_.RequestUpdate();
}

void TerrainEditMode::ToggleSplinesTool(const Guid& layer) noexcept {
    if (!modes_.CanEdit()) {
        return;
    }

    TerrainEditLayerList now(*target_);
    const TerrainEditLayerEntry* entry = now.Refresh(LayerTargetType()) ? now.Find(layer) : nullptr;
    if (entry == nullptr) {
        return; // 그사이 사라졌다
    }

    const bool isSplineLayer = entry->kind == ObjectTypeIdOf<TerrainSplineLayer>();
    if (isSplineLayer && kind_ != TerrainToolKind::Splines) {
        (void)SetTool(TerrainToolKind::Splines);
    } else {
        (void)SetToolMode(lastEditing_);
    }

    SetEditLayer(layer);
}

// --- spline layer

bool TerrainEditMode::LacksSplineLayer() const noexcept {
    const TerrainInfo* const info = target_->Info();
    if (info == nullptr || !target_->HasOwner()) {
        return false;
    }

    const auto found = TerrainSplineLayerUpdate::FindLayer(target_->GetWorld(), info->Owner());
    return found && !found.Value();
}

void TerrainEditMode::CreateSplineLayer(const ui::Element& from) noexcept {
    if (!CanSelectSplines()) {
        return;
    }

    auto name = target_->GetWorld().Objects().Names()->TryIntern(SplineLayerName);
    if (!name) {
        Log::Error(LogTerrainEditor, "The splines edit layer could not be created: {Error}",
                   ErrorCodeName(name.Error()));
        return;
    }

    FindOrCreateEditLayer(name.Value(), ObjectTypeIdOf<TerrainSplineLayer>(), from, {});
}

Optional<TerrainEditNotice> TerrainEditMode::SplineNotice() const noexcept {
    using Notice = TerrainEditNotice;
    const TerrainEditorMerge* const merge = target_->Merge();
    if (kind_ != TerrainToolKind::Splines || merge == nullptr) {
        return {};
    }

    if (merge->Splines().HasFailed(target_->TerrainGuid())) {
        return Notice{.kind = ui::NoticeKind::Error, .message = TerrainSplinesFailedText()};
    }

    // 메시의 Error는 Warning보다 먼저다. layer가 없는 지형도 메시는 놓는다.
    Optional<Notice> meshes;
    if (const TerrainEditorSplineMeshUpdate* const update = target_->SplineMeshes()) {
        if (update->HasFailed(target_->TerrainGuid())) {
            return Notice{.kind = ui::NoticeKind::Error,
                          .message = TerrainSplineMeshesFailedText()};
        }

        meshes = SplineMeshNotice(update->Issues(target_->TerrainGuid()));
        if (meshes && meshes->kind == ui::NoticeKind::Error) {
            return meshes;
        }
    }

    if (LacksSplineLayer()) {
        return Notice{.kind = ui::NoticeKind::Warning, .message = TerrainSplinesNoLayerText()};
    }

    // 칠이 옛것으로 남은 것이 칠하지 않은 것보다 급하다.
    const TerrainSplineLayerIssue* worst = nullptr;
    for (const TerrainSplineLayerIssue& issue : merge->Splines().Issues(target_->TerrainGuid())) {
        if (worst == nullptr || (issue.kind == TerrainSplineLayerIssueKind::UnreadableModulation &&
                                 worst->kind != issue.kind)) {
            worst = &issue;
        }
    }

    if (worst == nullptr) {
        return meshes;
    }

    const auto name = target_->GetWorld().Objects().Names()->Acquire(worst->layerName);
    const bool isStale = worst->kind == TerrainSplineLayerIssueKind::UnreadableModulation;
    return Notice{.kind = isStale ? ui::NoticeKind::Error : ui::NoticeKind::Warning,
                  .message = TerrainSplineIssueText(worst->kind,
                                                    name ? name.Value().View() : StringView("?"))};
}

// --- 지우기

bool TerrainEditMode::CanEditSplines(const ui::Element& from) noexcept {
    FinishPress();
    RefreshStale();
    if (!modes_.CanEdit() || kind_ != TerrainToolKind::Splines || IsDraggingSpline()) {
        return false;
    }

    if (const TerrainEditBlock block = Block(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
        return false;
    }

    return true;
}

void TerrainEditMode::DeleteSplines(StringView title, const ui::Element& from) noexcept {
    if (!HasSelectedSplines()) {
        return;
    }

    // 읽지 못한 까닭은 로그에 있다.
    Optional<TerrainSplineEdit> edit = splines_->Open();
    TerrainSplineIndices chosen;
    if (!edit || !splines_->ReadIndices(*edit, chosen)) {
        return;
    }

    WeakPtr<ui::Element> asker;
    if (const ui::Element* parent = from.Parent(); parent != nullptr) {
        asker = parent->FindChild(&from);
    }

    auto question = SharedPtr<SplineQuestion>::TryMake(allocator_, Move(*edit), Move(chosen), title,
                                                       Move(asker));
    if (!question) {
        LogSplineDeletion(question.Error());
        return;
    }

    splineQuestion_ = Move(question.Value());
    ContinueSplineDeletion();
}

void TerrainEditMode::ContinueSplineDeletion() noexcept {
    // 묻는 동안 답이 바로 오거나 도구가 바뀔 수 있어 하나를 더 쥔다.
    const SharedPtr<SplineQuestion> question = splineQuestion_;
    const auto needsAnswer = question->deletion.Advance();
    if (!needsAnswer) {
        splineQuestion_ = {};
        LogSplineDeletion(needsAnswer.Error());
        return;
    }

    if (!needsAnswer.Value()) {
        splineQuestion_ = {};
        (void)question->deletion.Finish(*splines_);
        FinishSplineCommand();
        return;
    }

    const SharedPtr<ui::Element> from = question->from.Lock();
    if (!from) {
        splineQuestion_ = {};
        Log::Warning(LogTerrainEditor, "The selected terrain splines were not deleted: the view "
                                       "that asks about joining them is gone");
        return;
    }

    const WeakPtr<SplineQuestion> weak = question;
    const auto answered = [this, weak](TerrainSplineJoinAnswer answer) noexcept {
        // 도구나 모드가 끝났거나 다시 지우기 시작했으면 이 답은 쓰지 않는다.
        if (const SharedPtr<SplineQuestion> asked = weak.Lock();
            asked && asked.Get() == splineQuestion_.Get()) {
            AnswerSplineDeletion(answer);
        }
    };
    if (!prompter_->AskJoinSplineNeighbors(
            *from, services_->shaper,
            Delegate<void(TerrainSplineJoinAnswer)>::CreateLambda(answered))) {
        splineQuestion_ = {}; // 까닭은 로그에 있다. 아무것도 지우지 않는다
    }
}

void TerrainEditMode::AnswerSplineDeletion(TerrainSplineJoinAnswer answer) noexcept {
    // 묻는 동안 layer가 잠기거나 Tryout이 시작되었을 수 있다. 레벨을 다시 맞추다 물음이 끝나기도
    // 한다.
    const SharedPtr<SplineQuestion> question = splineQuestion_;
    const SharedPtr<ui::Element> from = question->from.Lock();
    if (!from || !CanEditSplines(*from) || question.Get() != splineQuestion_.Get()) {
        splineQuestion_ = {};
        return;
    }

    if (auto taken = question->deletion.Answer(answer); !taken) {
        splineQuestion_ = {};
        LogSplineDeletion(taken.Error());
        return;
    }

    ContinueSplineDeletion();
}

void TerrainEditMode::FlipSplineSegments(const ui::Element& from) noexcept {
    if (HasSelectedSplines() && CanEditSplines(from)) {
        (void)splines_->FlipSegments();
        FinishSplineCommand();
    }
}

bool TerrainEditMode::CopySplines(bool needsAll) noexcept {
    TerrainSplineNetwork copied;
    usize skipped = 0;
    if (!HasSelectedSplines() || !splines_->CopyChosen(copied, skipped)) {
        return false;
    }

    if (needsAll && skipped != 0) {
        Log::Warning(LogTerrainEditor, "The selected terrain splines were not cut: the damaged "
                                       "ones cannot be put on the clipboard");
        return false;
    }

    return splineClipboard_.Write(copied, target_->GetWorld());
}

void TerrainEditMode::PasteSplines(const TerrainSplineNetwork& network, const Vec3d& offset,
                                   StringView title) noexcept {
    if (splines_->Paste(network, offset, title)) {
        modes_.ReturnGizmoMode(); // 새 점들을 골랐다
    }

    FinishSplineSelection();
}

editor::EditorModeEditState
TerrainEditMode::SplineCommandState(editor::EditorModeEdit edit) const noexcept {
    using State = editor::EditorModeEditState;
    switch (edit) {
    case editor::EditorModeEdit::Cut:
        // 모드가 켜진 동안 편집기의 자르기는 없다(UE).
        return HasSelectedSplines() ? State::Process : State::Halt;
    case editor::EditorModeEdit::Paste:
        return splineClipboard_.HasSplines() ? State::Process : State::Skip;
    case editor::EditorModeEdit::Copy:
    case editor::EditorModeEdit::Duplicate:
    case editor::EditorModeEdit::Delete:
        break;
    }

    return HasSelectedSplines() ? State::Process : State::Skip;
}

void TerrainEditMode::RunSplineCommand(editor::EditorModeEdit edit,
                                       const ui::Element& from) noexcept {
    if (edit == editor::EditorModeEdit::Copy) {
        FinishPress();
        RefreshStale();
        (void)CopySplines(false);
        return;
    }

    if (!CanEditSplines(from)) {
        return;
    }

    switch (edit) {
    case editor::EditorModeEdit::Cut:
        // 클립보드에 넣지 못한 것을 지우면 잃는다.
        if (CopySplines(true)) {
            DeleteSplines(SplineCutTitle, from);
        }

        break;
    case editor::EditorModeEdit::Delete:
        DeleteSplines(SplineDeleteTitle, from);
        break;
    case editor::EditorModeEdit::Paste:
        if (const Optional<TerrainSplineNetwork> pasted =
                splineClipboard_.Read(target_->GetWorld());
            pasted) {
            PasteSplines(*pasted, Vec3d(), SplinePasteTitle);
        }

        break;
    case editor::EditorModeEdit::Duplicate: {
        TerrainSplineNetwork copied;
        usize skipped = 0;
        if (splines_->CopyChosen(copied, skipped)) {
            PasteSplines(copied, SplineDuplicateOffset, SplineDuplicateTitle);
        }

        break;
    }
    case editor::EditorModeEdit::Copy:
        break;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
