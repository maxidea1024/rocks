#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigGoalGizmo.h"

#include "../../EditorAnimationLog.h"
#include "../IkRigSelection.h"
#include "../IkRigState.h"
#include "IkRigGoalDrag.h"
#include "IkRigGoalOffset.h"
#include "IkRigPreviewSolver.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>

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

} // namespace ik_rig_goal_gizmo

IkRigGoalGizmo::IkRigGoalGizmo(Allocator& allocator) noexcept : allocator_(allocator) {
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
    Hide();
    args_ = {};
}

void IkRigGoalGizmo::Update() noexcept {
    if (drag_.IsActive() && !args_.goals->IsActive()) {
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
    return isShown_ && args_.goals->CanBegin() && Frame().HasValue();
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
    if (part == EditorViewportGizmoPart::None || !TakeStart()) {
        return false;
    }

    if (!drag_.Begin(projection.Value(), state, part, pointer.pixel)) {
        args_.goals->Cancel();
        return false;
    }

    UpdateGuide();
    Redraw();
    return true;
}

bool IkRigGoalGizmo::TakeStart() noexcept {
    Array<Name> goals(allocator_);
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind != IkRigItemKind::Goal) {
            continue;
        }

        if (auto added = goals.TryPushBack(item.name); !added) {
            Log::Warning(LogEditorAnimation, "The selected goals could not be grabbed ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    startComponent_ = component_;
    hasMoved_ = false;
    return args_.goals->Begin(goals.View());
}

Result<void> IkRigGoalGizmo::Preview(const EditorViewportGizmoDelta& delta) noexcept {
    Array<IkRigGoalOffset> moved(allocator_);
    for (const IkRigGoalOffset& start : args_.goals->Starts()) {
        const Optional<IkRigGoalOffset> offset =
            ik_rig_goal_gizmo::Moved(start, startComponent_, delta);
        if (!offset.HasValue()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = moved.TryPushBack(offset.Value()); !added) {
            return added;
        }
    }

    return args_.goals->Show(moved.View());
}

void IkRigGoalGizmo::Step(const Vec2d& pixel) noexcept {
    if (!args_.goals->KeepsGoing()) {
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
    drag_.End();
    hasMoved_ = false;
    if (keep) {
        args_.goals->End(mode == EditorViewportGizmoMode::Rotate ? ik_rig_goal_gizmo::RotateTitle
                                                                 : ik_rig_goal_gizmo::MoveTitle);
    } else {
        args_.goals->Cancel();
    }

    UpdateGuide();
    Redraw();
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
