// 지형 편집 모드의 Splines 도구: 누름과 키, 지우기, 그리기(Docs/Design/Terrain 8.12.5절). 고르고
// 고치는 일은 TerrainSplineEditing, 끌기는 TerrainSplineDrag가 한다.
#include "TerrainEditMode.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/Spline/TerrainSplineDeletion.h"
#include "../Tools/Spline/TerrainSplineDrag.h"
#include "../Tools/Spline/TerrainSplineEditing.h"
#include "../Tools/Spline/TerrainSplineHandles.h"
#include "../Tools/Spline/TerrainSplinePicking.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/Splines/TerrainSplineIconStyle.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/TerrainSettings.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <UiCore/Element.h>
#include <World/World.h>

namespace rocks {

namespace {

using SplineGizmoMode = editor::EditorViewportGizmoMode;

Optional<editor::EditorViewportProjection>
SplineProjection(const editor::EditorViewportView& view) noexcept {
    return editor::EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

// 레벨의 지형마다 그 spline component로 call(component)을 부른다. spline이 없는 지형은 건너뛴다.
template <class Call>
Result<void> VisitSplines(const TerrainToolTarget& target, Call&& call) noexcept {
    World& world = target.GetWorld();
    const TerrainWorldSubsystem* const subsystem = target.Subsystem();
    const usize count = subsystem != nullptr ? subsystem->InfoCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const ObjectHandle owner = subsystem->InfoAt(index).Owner();
        const ObjectHandle component =
            owner.IsNull() ? ObjectHandle{} : TerrainSplinesComponent::Find(world, owner);
        if (component.IsNull()) {
            continue;
        }

        if (auto called = world.With<TerrainSplinesComponent>(component, call); !called) {
            return called;
        }
    }

    return Result<void>::Success();
}

void LogSplineDeletion(ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor,
               "The selected terrain splines could not be deleted; nothing was changed: {Error}",
               ErrorCodeName(error));
}

} // namespace

// 지우며 묻는 중인 일이다. 다음 물음도 처음 명령을 낸 요소 위에 띄운다.
struct TerrainEditMode::SplineQuestion {
    SplineQuestion(TerrainSplineEdit&& edit, TerrainSplineIndices&& chosen,
                   WeakPtr<ui::Element>&& asker) noexcept
        : deletion(Move(edit), Move(chosen)), from(Move(asker)) {
    }

    TerrainSplineDeletion deletion;
    WeakPtr<ui::Element> from;
};

// --- 켜고 끄기

Result<void> TerrainEditMode::MakeSplines(const TerrainSplineOptions& options) noexcept {
    auto selection = SharedPtr<TerrainSplineSelection>::TryMake(allocator_);
    if (!selection) {
        return Result<void>::Failure(selection.Error());
    }

    auto editing =
        UniquePtr<TerrainSplineEditing>::TryMake(allocator_, *target_, Move(selection.Value()));
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    auto drag = UniquePtr<TerrainSplineDrag>::TryMake(allocator_, *target_, *editing.Value());
    if (!drag) {
        return Result<void>::Failure(drag.Error());
    }

    splines_ = Move(editing.Value());
    splines_->Options() = options;
    splineDrag_ = Move(drag.Value());
    // 다른 viewport가 끌던 것을 따라온다.
    splineDrag_->SetOnMoved(
        Delegate<void()>::CreateLambda([this]() noexcept { modes_.RequestUpdate(); }));
    return Result<void>::Success();
}

TerrainSplineOptions TerrainEditMode::SplineOptions() const noexcept {
    return splines_ ? splines_->Options() : TerrainSplineOptions{};
}

void TerrainEditMode::EnterSplines() noexcept {
    // 도구를 떠난 동안의 undo가 되살린 것이 있을 수 있다.
    splines_->ForgetSelection();
    SelectOnly({});
    ShowSplines();
}

void TerrainEditMode::LeaveSplines() noexcept {
    splineQuestion_ = {};
    splineDrag_->Cancel();
    stopsSplineDrag_ = false;
    splines_->ForgetSelection();
    modes_.ReturnGizmoMode();
    HideSplines();
}

void TerrainEditMode::ForgetOtherSplines(const Guid& terrainGuid) noexcept {
    splineQuestion_ = {};
    splineDrag_->Cancel();
    if (!(splines_->Selection().terrain == terrainGuid)) {
        splines_->ForgetSelection();
    }
}

bool TerrainEditMode::IsDraggingSpline() const noexcept {
    return splineDrag_ && splineDrag_->IsDragging();
}

bool TerrainEditMode::HasSelectedSplines() const noexcept {
    return kind_ == TerrainToolKind::Splines && !splines_->Selection().IsEmpty();
}

// --- 그림 맞추기

TerrainSplineIconStyle TerrainEditMode::SplineIcon() const noexcept {
    const TerrainSettings* project = preferences_->ProjectSettings();
    return project == nullptr ? TerrainSplineIconStyle{}
                              : TerrainSplineIconStyle{.height = project->splineIconWorldZOffset,
                                                       .halfSize = project->splineIconScale};
}

void TerrainEditMode::ShowSplines() noexcept {
    Array<ObjectHandle> selected(TerrainAllocator());
    auto shown = splines_->Selection().CollectObjects(selected);
    if (shown) {
        const TerrainSplineIconStyle icon = SplineIcon();
        shown = VisitSplines(*target_, [&](TerrainSplinesComponent& component) noexcept {
            return component.ShowForTool(selected.View(), icon);
        });
    }

    if (!shown) {
        Log::Warning(LogTerrainEditor, "The terrain splines could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void TerrainEditMode::HideSplines() noexcept {
    // 없어진 component는 거둘 그림도 없다.
    (void)VisitSplines(*target_, [](TerrainSplinesComponent& component) noexcept {
        component.HideForTool();
        return Result<void>::Success();
    });
}

void TerrainEditMode::RefreshSplines() noexcept {
    if (kind_ != TerrainToolKind::Splines) {
        return;
    }

    (void)splines_->DropGone();
    // 다른 지형의 것을 눌렀거나, undo가 다른 지형에서 고른 것을 되살렸다.
    const TerrainSplineSelection& selection = splines_->Selection();
    if (!selection.IsEmpty() && !(selection.terrain == target_->TerrainGuid())) {
        ChangeTarget(selection.terrain);
        // 고른 것을 따라 옮긴 것이라 Inspector가 새것을 보인다.
        notedTerrain_ = target_->TerrainGuid();
    }

    // undo가 component를 새로 만들었을 수 있어 늘 맞춘다.
    ShowSplines();
}

void TerrainEditMode::FinishSplineCommand() noexcept {
    RefreshStale();
    modes_.RequestUpdate();
}

// --- 누름

bool TerrainEditMode::PressSpline(editor::EditorViewportView& view,
                                  const editor::EditorViewportPointer& pointer) noexcept {
    const Optional<editor::EditorViewportProjection> projection = SplineProjection(view);
    if (!projection || pointer.button != editor::EditorViewportButton::Left ||
        pointer.modifiers.alt) {
        return false;
    }

    RefreshStale();
    const TerrainEditBlock block = Block();
    if (kind_ != TerrainToolKind::Splines ||
        (block != TerrainEditBlock::None && !IsTerrainToolBlock(block))) {
        return false;
    }

    if (!pointer.modifiers.control) {
        // 나머지 누름은 카메라를 끌거나 OnClick이 된다.
        const Optional<TerrainSplineHandle> handle =
            block == TerrainEditBlock::None ? FindSplineHandle(view, *projection, pointer.pixel)
                                            : Optional<TerrainSplineHandle>();
        if (!handle || !splineDrag_->BeginTangent(*projection, *handle, pointer.pixel)) {
            return false;
        }

        press_ = Press::Spline;
        view.RequestRedraw();
        return true;
    }

    // 할 일이 없어도 먹는다. 넘기면 고른 것이 바뀐다.
    press_ = Press::Ignored;
    if (block == TerrainEditBlock::None) {
        AddSpline(*projection, pointer.pixel);
    } else if (target_->HitSurface(projection->PixelToRay(pointer.pixel))) {
        press_ = Press::Blocked;
        blocked_ = block;
    }

    view.RequestRedraw();
    return true;
}

void TerrainEditMode::AddSpline(const editor::EditorViewportProjection& projection,
                                const Vec2d& pixel) noexcept {
    const Optional<TerrainSplineHit> hit =
        TerrainSplinePicking::Find(target_->GetWorld(), projection, pixel, SplineIcon());
    const bool hasPoints = !splines_->Selection().points.IsEmpty();
    if (hit && !hit->isSegment && hasPoints && hit->terrain == target_->TerrainGuid()) {
        (void)splines_->JoinTo(hit->object);
        FinishSplineCommand();
        return;
    }

    const bool isSplit = hit && hit->isSegment && !hasPoints;
    if (isSplit && !(hit->terrain == target_->TerrainGuid())) {
        ChangeTarget(hit->terrain);
        ResetPicked();
        if (const TerrainEditBlock block = Block(); block != TerrainEditBlock::None) {
            press_ = Press::Blocked;
            blocked_ = block;
            modes_.RequestUpdate();
            return;
        }
    }

    const Ray<double> ray = projection.PixelToRay(pixel);
    const Optional<TerrainToolHit> surface = target_->HitSurface(ray);
    if (!surface) {
        return;
    }

    const Vec3d location = ray.origin + ray.direction * surface->distance;
    if (isSplit) {
        (void)splines_->Split(hit->object, location);
    } else if (splines_->AddPoint(location)) {
        modes_.ReturnGizmoMode(); // 새 점을 골랐다
    }

    FinishSplineCommand();
}

bool TerrainEditMode::OnClick(editor::EditorViewportView& view,
                              const editor::EditorViewportClick& click) noexcept {
    if (kind_ != TerrainToolKind::Splines || click.button != editor::EditorViewportButton::Left ||
        click.pointer.modifiers.alt || !modes_.CanEdit()) {
        return false;
    }

    RefreshStale();
    const Optional<editor::EditorViewportProjection> projection = SplineProjection(view);
    if (!projection || kind_ != TerrainToolKind::Splines || IsDraggingSpline()) {
        return true;
    }

    const Optional<TerrainSplineHit> hit = TerrainSplinePicking::Find(
        target_->GetWorld(), *projection, click.pointer.pixel, SplineIcon());
    const bool isAdding = click.pointer.modifiers.shift;
    if (hit) {
        (void)splines_->Select(*hit, isAdding);
        if (!splines_->Selection().Contains(hit->object)) {
            // Shift로 뺐다. gizmo는 그대로다(UE)
        } else if (hit->isSegment) {
            modes_.TakeGizmoMode(SplineGizmoMode::Scale); // 접선 손잡이가 보인다
        } else {
            modes_.ReturnGizmoMode();
        }
    } else if (!isAdding) {
        (void)splines_->ClearSelection();
    }

    FinishSplineCommand();
    ShowPicked(true);
    view.RequestRedraw();
    return true;
}

// --- 키

bool TerrainEditMode::KeySpline(editor::EditorViewportView& view,
                                const editor::EditorViewportKey& key) noexcept {
    const editor::EditorViewportModifiers& held = key.modifiers;
    if (held.alt || held.super) {
        return false;
    }

    RefreshStale();
    if (!HasSelectedSplines()) {
        return false;
    }

    using Command = bool (TerrainSplineEditing::*)() noexcept;
    Command command = nullptr;
    bool isEditing = true;
    if (held.control) {
        command = key.key == input::Key::A ? &TerrainSplineEditing::SelectConnected : nullptr;
        isEditing = false;
    } else if (key.key == input::Key::R) {
        command = &TerrainSplineEditing::RotatePoints;
    } else if (key.key == input::Key::T) {
        command = &TerrainSplineEditing::FlipTangents;
    } else if (key.key == input::Key::End) {
        command = &TerrainSplineEditing::SnapToGround;
    } else if (key.key == input::Key::F && !splines_->Selection().segments.IsEmpty()) {
        command = &TerrainSplineEditing::FlipSegments;
    } else if (key.key == input::Key::F4) {
        if (!key.repeat) {
            ShowPicked(true);
        }

        return true;
    }

    if (command == nullptr) {
        return false;
    }

    // 끄는 동안과 되풀이는 버린다. 넘기면 같은 key의 다른 명령(gizmo 방식, 보기 맞춤)이 된다.
    if (key.repeat || IsChanging()) {
        return true;
    }

    if (const TerrainEditBlock block = Block(); isEditing && block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(view, services_->shaper, block);
        return true;
    }

    (void)((*splines_).*command)();
    FinishSplineCommand();
    return true;
}

// --- 지우기

void TerrainEditMode::DeleteSplines(const ui::Element& from) noexcept {
    FinishPress();
    RefreshStale();
    if (!modes_.CanEdit() || !HasSelectedSplines() || IsDraggingSpline()) {
        return;
    }

    if (const TerrainEditBlock block = Block(); block != TerrainEditBlock::None) {
        prompter_->ShowBlocked(from, services_->shaper, block);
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

    auto question =
        SharedPtr<SplineQuestion>::TryMake(allocator_, Move(*edit), Move(chosen), Move(asker));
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
    if (auto taken = splineQuestion_->deletion.Answer(answer); !taken) {
        splineQuestion_ = {};
        LogSplineDeletion(taken.Error());
        return;
    }

    ContinueSplineDeletion();
}

// --- 그리기

Result<void> TerrainEditMode::ReadSplineHandles(const editor::EditorViewportView& view,
                                                const editor::EditorViewportProjection& projection,
                                                Array<TerrainSplineHandle>& out) const noexcept {
    out.Clear();
    const Optional<SplineGizmoMode> mode = view.GizmoMode();
    if (!mode || *mode != SplineGizmoMode::Scale || !projection.IsPerspective()) {
        return Result<void>::Success();
    }

    if (const TerrainSplineEdit* dragged = splineDrag_->Edited()) {
        return TerrainSplineHandle::Collect(*dragged, splineDrag_->Chosen(), out);
    }

    // 읽지 못한 까닭은 로그에 있다. 손잡이 없이 간다.
    const Optional<TerrainSplineEdit> edit = splines_->Open();
    TerrainSplineIndices chosen;
    return edit && splines_->ReadIndices(*edit, chosen)
               ? TerrainSplineHandle::Collect(*edit, chosen, out)
               : Result<void>::Success();
}

Optional<TerrainSplineHandle>
TerrainEditMode::FindSplineHandle(const editor::EditorViewportView& view,
                                  const editor::EditorViewportProjection& projection,
                                  const Vec2d& pixel) const noexcept {
    if (!HasSelectedSplines() || Block() != TerrainEditBlock::None) {
        return {};
    }

    Array<TerrainSplineHandle> handles(TerrainAllocator());
    if (auto read = ReadSplineHandles(view, projection, handles); !read) {
        Log::Warning(LogTerrainEditor, "The terrain spline tangents could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return {};
    }

    const TerrainSplineHandle* found = TerrainSplineHandle::Find(handles.View(), projection, pixel);
    return found != nullptr ? Optional<TerrainSplineHandle>(*found)
                            : Optional<TerrainSplineHandle>();
}

Result<void> TerrainEditMode::AppendSplines(const editor::EditorViewportView& view,
                                            const editor::EditorViewportProjection& projection,
                                            editor::SceneViewElements& elements) const noexcept {
    if (!HasSelectedSplines() || Block() != TerrainEditBlock::None) {
        return Result<void>::Success();
    }

    Array<TerrainSplineHandle> handles(TerrainAllocator());
    if (auto read = ReadSplineHandles(view, projection, handles); !read) {
        return read;
    }

    if (auto added =
            TerrainSplineHandle::Append(handles.View(), splineDrag_->GrabbedHandle(), elements);
        !added) {
        return added;
    }

    if (const TerrainSplineEdit* dragged = splineDrag_->Edited()) {
        return TerrainSplineHandle::AppendForwards(*dragged, splineDrag_->Chosen().points.View(),
                                                   elements);
    }

    if (splines_->Selection().points.IsEmpty()) {
        return Result<void>::Success();
    }

    const Optional<TerrainSplineEdit> edit = splines_->Open();
    TerrainSplineIndices chosen;
    return edit && splines_->ReadIndices(*edit, chosen)
               ? TerrainSplineHandle::AppendForwards(*edit, chosen.points.View(), elements)
               : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
