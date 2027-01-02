#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigGoalGizmo.h"

#include "../../EditorAnimationLog.h"
#include "../IkRigEdits.h"
#include "../IkRigSelection.h"
#include "../IkRigState.h"
#include "IkRigPreviewSolver.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>

namespace rocks::editor {

namespace ik_rig_goal_gizmo {

constexpr StringView MoveTitle = "Move Goals";
constexpr StringView RotateTitle = "Rotate Goals";

bool IsStill(const EditorViewportGizmoDelta& delta) noexcept {
    return delta.translation == Vec3d() && delta.rotation == Quatd::Identity();
}

Quatd UnitOf(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

// World에서 delta만큼 움직인 것을 메시의 축으로 옮겨 start에 더한다. component의 크기가 0이면 빈
// 값이다.
Optional<IkRigGoalOffset> Moved(const IkRigGoalOffset& start, const Transform& component,
                                const EditorViewportGizmoDelta& delta) noexcept {
    const auto translation = component.TryInverseTransformVector(delta.translation);
    if (!translation) {
        return {};
    }

    const Quatd turn = UnitOf(component.rotation);
    IkRigGoalOffset moved = start;
    moved.position += translation.Value();
    if (!(delta.rotation == Quatd::Identity())) {
        moved.rotation = UnitOf(turn.Conjugate() * delta.rotation * turn * UnitOf(start.rotation));
    }

    return moved;
}

const IkRigGoalOffset* FindOffset(Span<const IkRigGoalOffset> offsets, Name goal) noexcept {
    for (const IkRigGoalOffset& offset : offsets) {
        if (offset.goal == goal) {
            return &offset;
        }
    }

    return nullptr;
}

} // namespace ik_rig_goal_gizmo

IkRigGoalGizmo::IkRigGoalGizmo(Allocator& allocator) noexcept
    : allocator_(allocator), start_(allocator) {
}

IkRigGoalGizmo::~IkRigGoalGizmo() noexcept {
    Release();
}

void IkRigGoalGizmo::Start(const StartArgs& args) noexcept {
    args_ = args;
}

void IkRigGoalGizmo::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    FinishDrag(true);
    args_.solver->ReleaseGoals();
    isSettling_ = false;
    Hide();
    args_ = {};
}

void IkRigGoalGizmo::Update() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    if (isSettling_) {
        // state가 에셋을 다시 읽은 뒤라 다음 풀기부터 적힌 값이 쓰인다.
        isSettling_ = false;
        args_.solver->ReleaseGoals();
    }

    if (IsInterrupted()) {
        FinishDrag(false);
    }
}

// ---- 틀 ----

Optional<EditorViewportGizmoFrame> IkRigGoalGizmo::Frame() const noexcept {
    if (args_.state == nullptr) {
        return {};
    }

    const IkRigPreviewGoal* first = nullptr;
    const IkRigPreviewGoal* last = nullptr;
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        const IkRigPreviewGoal* const goal =
            item.kind == IkRigItemKind::Goal ? args_.solver->FindGoal(item.name) : nullptr;
        if (goal != nullptr) {
            first = first == nullptr ? goal : first;
            last = goal;
        }
    }

    if (last == nullptr) {
        return {};
    }

    const Quatd rotation = ik_rig_goal_gizmo::UnitOf(component_.rotation) * first->place.rotation;
    return EditorViewportGizmoFrame{.origin = component_.TransformPoint(last->place.translation),
                                    .axisX = rotation.GetAxisX(),
                                    .axisY = rotation.GetAxisY(),
                                    .axisZ = rotation.GetAxisZ()};
}

bool IkRigGoalGizmo::CanGrab() const noexcept {
    return isShown_ && !isSettling_ && args_.state->CanEdit() && Frame().HasValue();
}

Optional<EditorViewportProjection> IkRigGoalGizmo::Projection() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

EditorViewportGizmoState IkRigGoalGizmo::StateOf(const EditorViewportGizmoFrame& frame,
                                                 float dpiScale) const noexcept {
    return {.mode = mode_,
            .frame = frame,
            .hovered = drag_.IsActive() ? EditorViewportGizmoPart::None : hovered_,
            .active = drag_.Part(),
            .dpiScale = dpiScale};
}

// ---- 그리기 ----

Result<void> IkRigGoalGizmo::Append(const Transform& component,
                                    const EditorViewportProjection& projection,
                                    SceneViewElements& out) noexcept {
    isShown_ = true;
    component_ = component;
    // 끄는 중에도 카메라는 바뀐다(휠).
    UpdateGuide();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    return frame.HasValue()
               ? AppendEditorViewportGizmo(
                     projection, StateOf(frame.Value(), args_.viewport->View().DpiScale()), out)
               : Result<void>::Success();
}

void IkRigGoalGizmo::Hide() noexcept {
    isShown_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void IkRigGoalGizmo::UpdateGuide() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    const float dpiScale = args_.viewport->View().DpiScale();
    Optional<EditorViewportGizmoGuide> guide;
    if (isShown_ && (drag_.IsActive() || hovered_ != EditorViewportGizmoPart::None)) {
        const Optional<EditorViewportProjection> projection = Projection();
        const Optional<EditorViewportGizmoFrame> frame = Frame();
        if (projection.HasValue() && frame.HasValue()) {
            guide = MakeEditorViewportGizmoGuide(projection.Value(),
                                                 StateOf(frame.Value(), dpiScale), drag_.Info());
        }
    }

    args_.guide->SetGuide(guide, dpiScale);
}

void IkRigGoalGizmo::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

// ---- 모드 ----

bool IkRigGoalGizmo::IsModeActive(EditorViewportGizmoMode mode) const noexcept {
    return mode == mode_ && Frame().HasValue();
}

bool IkRigGoalGizmo::CanSetMode(EditorViewportGizmoMode mode) const noexcept {
    return mode != EditorViewportGizmoMode::Scale && CanCycleMode();
}

void IkRigGoalGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (!CanSetMode(mode) || mode == mode_) {
        return;
    }

    mode_ = mode;
    // 다음 움직임이 새 모양에서 다시 정한다.
    SetHovered(EditorViewportGizmoPart::None);
    Redraw();
}

bool IkRigGoalGizmo::CanCycleMode() const noexcept {
    return !drag_.IsActive() && Frame().HasValue();
}

void IkRigGoalGizmo::CycleMode() noexcept {
    if (mode_ == EditorViewportGizmoMode::Translate) {
        SetMode(EditorViewportGizmoMode::Rotate);
    } else if (mode_ == EditorViewportGizmoMode::Rotate) {
        SetMode(EditorViewportGizmoMode::Translate);
    }
}

// ---- 끌기 ----

bool IkRigGoalGizmo::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (pointer.button != EditorViewportButton::Left || drag_.IsActive() || !CanGrab()) {
        return false;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    if (!projection.HasValue()) {
        return false;
    }

    const EditorViewportGizmoState state = StateOf(Frame().Value(), pointer.dpiScale);
    const EditorViewportGizmoPart part =
        HitTestEditorViewportGizmo(projection.Value(), state, pointer.pixel);
    if (part == EditorViewportGizmoPart::None || !TakeStart() ||
        !drag_.Begin(projection.Value(), state, part, pointer.pixel)) {
        return false;
    }

    UpdateGuide();
    Redraw();
    return true;
}

bool IkRigGoalGizmo::TakeStart() noexcept {
    // 메시에 없는 본의 목표도 함께 옮긴다.
    const SharedPtr<const IkRigTemplate>& rig = args_.state->Template();
    start_.Clear();
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        const int32 index = item.kind == IkRigItemKind::Goal ? rig->FindGoal(item.name) : -1;
        if (index < 0) {
            continue;
        }

        const IkRigGoalPreview& preview = rig->Goals()[static_cast<usize>(index)].preview;
        IkRigGoalOffset offset;
        offset.goal = item.name;
        offset.position = preview.positionOffset;
        offset.rotation = preview.rotationOffset;
        if (auto added = start_.TryPushBack(offset); !added) {
            Log::Warning(LogEditorAnimation, "The selected goals could not be grabbed ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    startComponent_ = component_;
    rigRevision_ = args_.state->Revision();
    selectionRevision_ = args_.state->Selection().Revision();
    hasMoved_ = false;
    return !start_.IsEmpty();
}

bool IkRigGoalGizmo::IsInterrupted() const noexcept {
    return drag_.IsActive() && (args_.state->Revision() != rigRevision_ ||
                                args_.state->Selection().Revision() != selectionRevision_);
}

Result<void> IkRigGoalGizmo::Preview(const EditorViewportGizmoDelta& delta) noexcept {
    Array<IkRigGoalOffset> moved(allocator_);
    for (const IkRigGoalOffset& start : start_) {
        const Optional<IkRigGoalOffset> offset =
            ik_rig_goal_gizmo::Moved(start, startComponent_, delta);
        if (!offset.HasValue()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = moved.TryPushBack(offset.Value()); !added) {
            return added;
        }
    }

    return args_.solver->HoldGoals(moved.View());
}

void IkRigGoalGizmo::Step(const Vec2d& pixel) noexcept {
    if (IsInterrupted()) {
        // 다른 쪽이 고친 것에 시작할 때의 값을 덮어쓰지 않는다.
        FinishDrag(false);
        return;
    }

    const EditorViewportGizmoDelta delta = drag_.Update(pixel);
    if (!hasMoved_ && ik_rig_goal_gizmo::IsStill(delta)) {
        return;
    }

    if (auto shown = Preview(delta); !shown) {
        Log::Warning(LogEditorAnimation, "The selected goals could not be moved ({Error})",
                     ErrorCodeName(shown.Error()));
        FinishDrag(false);
        return;
    }

    hasMoved_ = true;
    UpdateGuide();
    Redraw();
}

void IkRigGoalGizmo::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive()) {
        Step(pointer.pixel);
    }
}

void IkRigGoalGizmo::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    Step(pointer.pixel);
    FinishDrag(true);
    UpdateHover(pointer);
}

void IkRigGoalGizmo::OnPressLost() noexcept {
    FinishDrag(true);
    if (args_.viewport != nullptr) {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

bool IkRigGoalGizmo::Cancel() noexcept {
    const bool wasDragging = drag_.IsActive();
    FinishDrag(false);
    return wasDragging;
}

void IkRigGoalGizmo::FinishDrag(bool keep) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(drag_.Part());
    // 쓰는 동안의 알림이 이 끌기를 다시 끝내지 않게 먼저 닫는다.
    drag_.End();
    // 실패는 IkRigEdits가 알린다.
    isSettling_ = hasMoved_ && keep && Commit(mode).IsOk();
    hasMoved_ = false;
    if (!isSettling_) {
        args_.solver->ReleaseGoals();
    }

    UpdateGuide();
    Redraw();
}

Result<void> IkRigGoalGizmo::Commit(EditorViewportGizmoMode mode) noexcept {
    using namespace ik_rig_goal_gizmo;
    const Span<const IkRigGoalOffset> held = args_.solver->HeldGoals();
    Array<Name> names(allocator_);
    for (const IkRigGoalOffset& offset : held) {
        if (auto added = names.TryPushBack(offset.goal); !added) {
            return added;
        }
    }

    const StringView title = mode == EditorViewportGizmoMode::Rotate ? RotateTitle : MoveTitle;
    return args_.edits->EditGoals(names.View(), title, [held](IkRigGoal& goal) noexcept {
        const IkRigGoalOffset* const offset = FindOffset(held, goal.name);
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

// ---- 커서 ----

void IkRigGoalGizmo::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (drag_.IsActive() || args_.viewport == nullptr) {
        return;
    }

    if (pointer.HasValue()) {
        UpdateHover(pointer.Value());
    } else {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void IkRigGoalGizmo::UpdateHover(const EditorViewportPointer& pointer) noexcept {
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    if (const Optional<EditorViewportProjection> projection = Projection();
        projection.HasValue() && CanGrab()) {
        part = HitTestEditorViewportGizmo(
            projection.Value(), StateOf(Frame().Value(), pointer.dpiScale), pointer.pixel);
    }

    SetHovered(part);
}

void IkRigGoalGizmo::SetHovered(EditorViewportGizmoPart part) noexcept {
    if (part == hovered_) {
        return;
    }

    hovered_ = part;
    UpdateGuide();
    Redraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
