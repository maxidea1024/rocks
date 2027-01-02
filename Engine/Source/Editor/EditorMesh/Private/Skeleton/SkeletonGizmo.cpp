#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonGizmo.h"

#include "../EditorMeshLog.h"
#include "SkeletonBonePose.h"
#include "SkeletonEditing.h"
#include "SkeletonSocketMotion.h"
#include "SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonPose.h>

namespace rocks::editor {

namespace skeleton_gizmo_file {

namespace {

// UE FSkeletonSelectionEditMode::StartTracking의 제목이다. UE는 크기도 "Translate Socket"과
// "Translate Bone"이다.
StringView DragTitle(EditorViewportGizmoMode mode, bool socket) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Rotate:
        return socket ? StringView("Rotate Socket") : StringView("Rotate Bone");
    case EditorViewportGizmoMode::Scale:
        return socket ? StringView("Scale Socket") : StringView("Scale Bone");
    case EditorViewportGizmoMode::Translate:
    case EditorViewportGizmoMode::Select:
        break;
    }

    return socket ? StringView("Translate Socket") : StringView("Translate Bone");
}

bool IsStill(const EditorViewportGizmoDelta& delta) noexcept {
    return delta.translation == Vec3d() && delta.rotation == Quatd::Identity() &&
           delta.scale == Vec3d::One();
}

} // namespace

} // namespace skeleton_gizmo_file

using namespace skeleton_gizmo_file;

SkeletonGizmo::~SkeletonGizmo() noexcept {
    Release();
}

void SkeletonGizmo::Start(const StartArgs& args) noexcept {
    args_ = args;
}

void SkeletonGizmo::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    FinishDrag(true);
    Hide();
    args_ = {};
}

// ---- 대상과 틀 ----

uint32 SkeletonGizmo::Target() const noexcept {
    if (args_.state == nullptr) {
        return NoSkeletonItem;
    }

    const Span<const SkeletonItemRef> items = args_.state->Selection().Items();
    if (items.IsEmpty()) {
        return NoSkeletonItem;
    }

    const SkeletonItemRef& last = items[items.Size() - 1];
    const bool isBone = last.kind == SkeletonItemKind::Bone && args_.bones != nullptr;
    return last.IsSocket() || isBone ? args_.state->Model().Find(last) : NoSkeletonItem;
}

uint32 SkeletonGizmo::JointOf(const SkeletonItemRef& ref) const noexcept {
    const uint32 joint = args_.pose->Find(ref);
    return joint != NoSkeletonJoint && args_.pose->Joints()[joint].evaluated ? joint
                                                                             : NoSkeletonJoint;
}

Optional<EditorViewportGizmoFrame> SkeletonGizmo::Frame() const noexcept {
    const uint32 item = Target();
    if (item == NoSkeletonItem) {
        return {};
    }

    const SkeletonModel& model = args_.state->Model();
    const SkeletonItemRef& ref = model.Items()[item].ref;
    Optional<Transform> place;
    if (ref.IsSocket()) {
        place = SkeletonSocketPose(model, *args_.pose, item, args_.state->SocketFilter());
    } else if (const uint32 joint = JointOf(ref); joint != NoSkeletonJoint) {
        place = args_.pose->Transforms()[joint];
    }

    if (!place.HasValue()) {
        return {};
    }

    const Transform& pose = place.Value();
    return EditorViewportGizmoFrame{.origin = pose.translation,
                                    .axisX = pose.rotation.GetAxisX(),
                                    .axisY = pose.rotation.GetAxisY(),
                                    .axisZ = pose.rotation.GetAxisZ()};
}

bool SkeletonGizmo::CanGrab() const noexcept {
    const uint32 item = visible_ ? Target() : NoSkeletonItem;
    if (item == NoSkeletonItem) {
        return false;
    }

    // 본의 자세는 에셋이 아니라서 고칠 수 없는 메시에서도 바꾼다.
    const SkeletonItemRef& ref = args_.state->Model().Items()[item].ref;
    return !ref.IsSocket() || args_.editing->CanEdit(ref.kind);
}

Optional<EditorViewportProjection> SkeletonGizmo::Projection() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

EditorViewportGizmoState SkeletonGizmo::StateOf(const EditorViewportGizmoFrame& frame,
                                                float dpiScale) const noexcept {
    return {.mode = mode_,
            .frame = frame,
            .hovered = drag_.IsActive() ? EditorViewportGizmoPart::None : hovered_,
            .active = drag_.Part(),
            .scaleDrag = drag_.Info().scalePixels,
            .dpiScale = dpiScale,
            .axisScale = args_.viewport->GizmoScale()};
}

// ---- 그리기 ----

Result<void> SkeletonGizmo::Append(const EditorViewportProjection& projection,
                                   SceneViewElements& out) noexcept {
    visible_ = true;
    // 끄는 중에도 카메라는 바뀐다(휠).
    UpdateGuide();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    return frame.HasValue()
               ? AppendEditorViewportGizmo(
                     projection, StateOf(frame.Value(), args_.viewport->View().DpiScale()), out)
               : Result<void>::Success();
}

void SkeletonGizmo::Hide() noexcept {
    visible_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void SkeletonGizmo::UpdateGuide() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    const float dpiScale = args_.viewport->View().DpiScale();
    Optional<EditorViewportGizmoGuide> guide;
    if (visible_ && (drag_.IsActive() || hovered_ != EditorViewportGizmoPart::None)) {
        const Optional<EditorViewportProjection> projection = Projection();
        const Optional<EditorViewportGizmoFrame> frame = Frame();
        if (projection.HasValue() && frame.HasValue()) {
            guide = MakeEditorViewportGizmoGuide(projection.Value(),
                                                 StateOf(frame.Value(), dpiScale), drag_.Info());
        }
    }

    args_.guide->SetGuide(guide, dpiScale);
}

void SkeletonGizmo::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

// ---- 모드 ----

bool SkeletonGizmo::IsModeActive(EditorViewportGizmoMode mode) const noexcept {
    return mode == mode_ && Frame().HasValue();
}

bool SkeletonGizmo::CanSetMode(EditorViewportGizmoMode mode) const noexcept {
    (void)mode;
    return CanCycleMode();
}

void SkeletonGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (!CanSetMode(mode) || mode == mode_) {
        return;
    }

    mode_ = mode;
    // 다음 움직임이 새 모양에서 다시 정한다.
    SetHovered(EditorViewportGizmoPart::None);
    Redraw();
}

bool SkeletonGizmo::CanCycleMode() const noexcept {
    return !drag_.IsActive() && Frame().HasValue();
}

void SkeletonGizmo::CycleMode() noexcept {
    switch (mode_) {
    case EditorViewportGizmoMode::Translate:
        SetMode(EditorViewportGizmoMode::Rotate);
        return;
    case EditorViewportGizmoMode::Rotate:
        SetMode(EditorViewportGizmoMode::Scale);
        return;
    case EditorViewportGizmoMode::Scale:
        SetMode(EditorViewportGizmoMode::Translate);
        return;
    case EditorViewportGizmoMode::Select:
        return;
    }
}

void SkeletonGizmo::OnTargetChanged() noexcept {
    if (args_.viewport != nullptr && !drag_.IsActive()) {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void SkeletonGizmo::OnAssetsRead() noexcept {
    // 다른 쪽이 고친 것에 시작할 때의 값을 덮어쓰지 않는다.
    FinishDrag(false);
    OnTargetChanged();
}

// ---- 끌기 ----

bool SkeletonGizmo::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive() || !CanGrab()) {
        return false;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection.HasValue() || !frame.HasValue()) {
        return false;
    }

    const EditorViewportGizmoState state = StateOf(frame.Value(), pointer.dpiScale);
    const EditorViewportGizmoPart part =
        HitTestEditorViewportGizmo(projection.Value(), state, pointer.pixel);
    if (part == EditorViewportGizmoPart::None ||
        !TakeStart(args_.state->Model().Items()[Target()]) ||
        !drag_.Begin(projection.Value(), state, part, pointer.pixel)) {
        return false;
    }

    // 복제는 소켓에만 있다.
    duplicates_ = target_.IsSocket() && pointer.modifiers.alt &&
                  EditorViewportGizmoModeOf(part) == EditorViewportGizmoMode::Translate;
    moved_ = false;
    UpdateGuide();
    Redraw();
    return true;
}

bool SkeletonGizmo::TakeStart(const SkeletonItem& item) noexcept {
    // 틀이 있으므로 소켓의 부모와 본의 관절도 자세에 있다.
    if (!item.ref.IsSocket()) {
        target_ = item.ref;
        offset_ = args_.bones->Find(item.ref.name);
        poseRevision_ = args_.bones->Revision();
        joint_ = args_.pose->Bases()[JointOf(item.ref)];
        return true;
    }

    const auto start = args_.editing->ReadSocket(item.ref);
    if (!start) {
        Log::Warning(LogEditorMesh, "The gizmo could not read the selected socket ({Error})",
                     ErrorCodeName(start.Error()));
        return false;
    }

    target_ = item.ref;
    start_ = start.Value();
    joint_ =
        item.parent != NoSkeletonItem
            ? args_.pose
                  ->Transforms()[args_.pose->Find(args_.state->Model().Items()[item.parent].ref)]
            : Transform();
    return true;
}

bool SkeletonGizmo::IsInterrupted() const noexcept {
    // 잡기만 하고 움직이지 않은 소켓의 값이 바뀌면 OnAssetsRead가 끌기를 끝낸다.
    return target_.IsSocket() ? moved_ && !args_.state->Preview().HasValue()
                              : args_.bones->Revision() != poseRevision_;
}

bool SkeletonGizmo::Preview(const EditorViewportGizmoDelta& delta) noexcept {
    if (target_.IsSocket()) {
        return args_.state->PreviewSocket({.socket = target_,
                                           .value = MoveBoneSocket(start_, joint_, delta),
                                           .duplicate = duplicates_});
    }

    // 처음 자리로 돌아온 끌기는 값을 하나도 바꾸지 않는다.
    const PreviewBoneOffset change{
        .bone = target_.name,
        .offset = IsStill(delta) ? offset_ : MoveBoneOffset(offset_, joint_, delta)};
    if (auto shown = args_.bones->Preview({&change, 1}); !shown) {
        Log::Warning(LogEditorMesh, "The gizmo could not move the selected bone ({Error})",
                     ErrorCodeName(shown.Error()));
        return false;
    }

    poseRevision_ = args_.bones->Revision();
    return true;
}

void SkeletonGizmo::Step(const Vec2d& pixel) noexcept {
    if (IsInterrupted()) {
        // 시작할 때의 값으로 덮어쓰지 않는다.
        FinishDrag(false);
        return;
    }

    const EditorViewportGizmoDelta delta = drag_.Update(pixel, args_.viewport->CurrentSnap());
    if (!moved_ && IsStill(delta)) {
        return;
    }

    const bool wasMoved = moved_;
    moved_ = Preview(delta);
    if (!moved_) {
        // 소켓이 없어졌거나 본을 그 값으로 옮길 수 없다. 앞의 미리 보기는 버린다.
        moved_ = wasMoved;
        FinishDrag(false);
        return;
    }

    UpdateGuide();
    Redraw();
}

void SkeletonGizmo::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive()) {
        Step(pointer.pixel);
    }
}

void SkeletonGizmo::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    Step(pointer.pixel);
    FinishDrag(true);
    UpdateHover(pointer);
}

void SkeletonGizmo::OnPressLost() noexcept {
    FinishDrag(true);
    OnTargetChanged();
}

void SkeletonGizmo::FinishDrag(bool keep) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    const bool socket = target_.IsSocket();
    const StringView title = DragTitle(EditorViewportGizmoModeOf(drag_.Part()), socket);
    // 쓰는 동안의 알림이 이 끌기를 다시 끝내지 않게 먼저 닫는다.
    drag_.End();
    const bool moved = moved_;
    moved_ = false;
    // 실패는 편집과 자세가 알린다.
    if (moved && keep) {
        (void)(socket ? args_.editing->CommitPreview(title) : args_.bones->Commit(title));
    } else if (moved && socket) {
        args_.state->EndPreview();
    } else if (moved) {
        args_.bones->CancelPreview();
    }

    duplicates_ = false;
    UpdateGuide();
    Redraw();
}

// ---- 커서 ----

void SkeletonGizmo::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (drag_.IsActive()) {
        return;
    }

    if (pointer.HasValue()) {
        UpdateHover(pointer.Value());
    } else {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void SkeletonGizmo::UpdateHover(const EditorViewportPointer& pointer) noexcept {
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    if (CanGrab()) {
        const Optional<EditorViewportProjection> projection = Projection();
        const Optional<EditorViewportGizmoFrame> frame = Frame();
        if (projection.HasValue() && frame.HasValue()) {
            part = HitTestEditorViewportGizmo(
                projection.Value(), StateOf(frame.Value(), pointer.dpiScale), pointer.pixel);
        }
    }

    SetHovered(part);
}

void SkeletonGizmo::SetHovered(EditorViewportGizmoPart part) noexcept {
    if (part == hovered_) {
        return;
    }

    hovered_ = part;
    UpdateGuide();
    Redraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
