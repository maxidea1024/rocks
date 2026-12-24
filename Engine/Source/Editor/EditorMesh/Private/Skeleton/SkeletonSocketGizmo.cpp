#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketGizmo.h"

#include "../EditorMeshLog.h"
#include "SkeletonDraw.h"
#include "SkeletonPose.h"
#include "SkeletonSocketEditing.h"
#include "SkeletonSocketMotion.h"
#include "SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>

namespace rocks::editor {

namespace skeleton_socket_gizmo_file {

namespace {

// UE FSkeletonSelectionEditMode::StartTracking의 제목이다. UE는 크기도 "Translate Socket"이다.
StringView DragTitle(EditorViewportGizmoMode mode) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Rotate:
        return "Rotate Socket";
    case EditorViewportGizmoMode::Scale:
        return "Scale Socket";
    case EditorViewportGizmoMode::Translate:
    case EditorViewportGizmoMode::Select:
        break;
    }

    return "Translate Socket";
}

bool IsStill(const EditorViewportGizmoDelta& delta) noexcept {
    return delta.translation == Vec3d() && delta.rotation == Quatd::Identity() &&
           delta.scale == Vec3d::One();
}

} // namespace

} // namespace skeleton_socket_gizmo_file

using namespace skeleton_socket_gizmo_file;

SkeletonSocketGizmo::~SkeletonSocketGizmo() noexcept {
    Release();
}

void SkeletonSocketGizmo::Start(const StartArgs& args) noexcept {
    args_ = args;
}

void SkeletonSocketGizmo::Release() noexcept {
    if (args_.viewport == nullptr) {
        return;
    }

    FinishDrag(true);
    Hide();
    args_ = {};
}

// ---- 대상과 틀 ----

uint32 SkeletonSocketGizmo::Target() const noexcept {
    if (args_.state == nullptr) {
        return NoSkeletonItem;
    }

    const Span<const SkeletonItemRef> items = args_.state->Selection().Items();
    return !items.IsEmpty() && items[items.Size() - 1].IsSocket()
               ? args_.state->Model().Find(items[items.Size() - 1])
               : NoSkeletonItem;
}

Optional<EditorViewportGizmoFrame> SkeletonSocketGizmo::Frame() const noexcept {
    const uint32 item = Target();
    if (item == NoSkeletonItem) {
        return {};
    }

    const Optional<Transform> place =
        SkeletonSocketPose(args_.state->Model(), *args_.pose, item, args_.state->SocketFilter());
    if (!place.HasValue()) {
        return {};
    }

    const Transform& pose = place.Value();
    return EditorViewportGizmoFrame{.origin = pose.translation,
                                    .axisX = pose.rotation.GetAxisX(),
                                    .axisY = pose.rotation.GetAxisY(),
                                    .axisZ = pose.rotation.GetAxisZ()};
}

bool SkeletonSocketGizmo::CanGrab() const noexcept {
    const uint32 item = visible_ ? Target() : NoSkeletonItem;
    return item != NoSkeletonItem &&
           args_.editing->CanEdit(args_.state->Model().Items()[item].ref.kind);
}

Optional<EditorViewportProjection> SkeletonSocketGizmo::Projection() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

EditorViewportGizmoState SkeletonSocketGizmo::StateOf(const EditorViewportGizmoFrame& frame,
                                                      float dpiScale) const noexcept {
    return {.mode = mode_,
            .frame = frame,
            .hovered = drag_.IsActive() ? EditorViewportGizmoPart::None : hovered_,
            .active = drag_.Part(),
            .scaleDrag = drag_.Info().scalePixels,
            .dpiScale = dpiScale};
}

// ---- 그리기 ----

Result<void> SkeletonSocketGizmo::Append(const EditorViewportProjection& projection,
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

void SkeletonSocketGizmo::Hide() noexcept {
    visible_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void SkeletonSocketGizmo::UpdateGuide() noexcept {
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

void SkeletonSocketGizmo::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

// ---- 모드 ----

bool SkeletonSocketGizmo::IsModeActive(EditorViewportGizmoMode mode) const noexcept {
    return mode == mode_ && Target() != NoSkeletonItem;
}

bool SkeletonSocketGizmo::CanSetMode(EditorViewportGizmoMode mode) const noexcept {
    (void)mode;
    return CanCycleMode();
}

void SkeletonSocketGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (!CanSetMode(mode) || mode == mode_) {
        return;
    }

    mode_ = mode;
    // 다음 움직임이 새 모양에서 다시 정한다.
    SetHovered(EditorViewportGizmoPart::None);
    Redraw();
}

bool SkeletonSocketGizmo::CanCycleMode() const noexcept {
    return !drag_.IsActive() && Target() != NoSkeletonItem;
}

void SkeletonSocketGizmo::CycleMode() noexcept {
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

void SkeletonSocketGizmo::OnTargetChanged() noexcept {
    if (args_.viewport != nullptr && !drag_.IsActive()) {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void SkeletonSocketGizmo::OnModelChanged() noexcept {
    // 다른 쪽이 고친 소켓에 시작할 때의 값을 덮어쓰지 않는다.
    FinishDrag(false);
    OnTargetChanged();
}

// ---- 끌기 ----

bool SkeletonSocketGizmo::OnLeftDown(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive() || !CanGrab()) {
        return false;
    }

    const Optional<EditorViewportProjection> projection = Projection();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    if (!projection.HasValue() || !frame.HasValue()) {
        return false;
    }

    const SkeletonModel& model = args_.state->Model();
    const SkeletonItem& item = model.Items()[Target()];
    const auto start = args_.editing->ReadSocket(item.ref);
    if (!start) {
        Log::Warning(LogEditorMesh, "The gizmo could not read the selected socket ({Error})",
                     ErrorCodeName(start.Error()));
        return false;
    }

    const EditorViewportGizmoState state = StateOf(frame.Value(), pointer.dpiScale);
    const EditorViewportGizmoPart part =
        HitTestEditorViewportGizmo(projection.Value(), state, pointer.pixel);
    if (part == EditorViewportGizmoPart::None ||
        !drag_.Begin(projection.Value(), state, part, pointer.pixel)) {
        return false;
    }

    socket_ = item.ref;
    start_ = start.Value();
    // 틀이 있으므로 부모의 관절도 자세에 있다.
    joint_ = item.parent != NoSkeletonItem
                 ? args_.pose->Transforms()[args_.pose->Find(model.Items()[item.parent].ref)]
                 : Transform();
    duplicates_ = pointer.modifiers.alt &&
                  EditorViewportGizmoModeOf(part) == EditorViewportGizmoMode::Translate;
    moved_ = false;
    UpdateGuide();
    Redraw();
    return true;
}

void SkeletonSocketGizmo::Step(const Vec2d& pixel) noexcept {
    if (moved_ && !args_.state->Preview().HasValue()) {
        // 에셋을 다시 읽어 미리 보기가 끝났다.
        FinishDrag(false);
        return;
    }

    const EditorViewportGizmoDelta delta = drag_.Update(pixel);
    if (!moved_ && IsStill(delta)) {
        return;
    }

    moved_ = args_.state->PreviewSocket({.socket = socket_,
                                         .value = MoveBoneSocket(start_, joint_, delta),
                                         .duplicate = duplicates_});
    if (!moved_) {
        // 소켓이 없어졌다.
        FinishDrag(false);
        return;
    }

    UpdateGuide();
    Redraw();
}

void SkeletonSocketGizmo::OnLeftDrag(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive()) {
        Step(pointer.pixel);
    }
}

void SkeletonSocketGizmo::OnLeftUp(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    Step(pointer.pixel);
    FinishDrag(true);
    UpdateHover(pointer);
}

void SkeletonSocketGizmo::OnLeftLost() noexcept {
    FinishDrag(true);
    OnTargetChanged();
}

void SkeletonSocketGizmo::FinishDrag(bool keep) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    const StringView title = DragTitle(EditorViewportGizmoModeOf(drag_.Part()));
    // 쓰는 동안의 알림이 이 끌기를 다시 끝내지 않게 먼저 닫는다.
    drag_.End();
    if (moved_ && keep) {
        // 실패는 편집이 알린다.
        (void)args_.editing->CommitPreview(title);
    } else if (moved_) {
        args_.state->EndPreview();
    }

    duplicates_ = false;
    moved_ = false;
    UpdateGuide();
    Redraw();
}

// ---- 커서 ----

void SkeletonSocketGizmo::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (drag_.IsActive()) {
        return;
    }

    if (pointer.HasValue()) {
        UpdateHover(pointer.Value());
    } else {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void SkeletonSocketGizmo::UpdateHover(const EditorViewportPointer& pointer) noexcept {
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

void SkeletonSocketGizmo::SetHovered(EditorViewportGizmoPart part) noexcept {
    if (part == hovered_) {
        return;
    }

    hovered_ = part;
    UpdateGuide();
    Redraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
