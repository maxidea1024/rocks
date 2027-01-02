#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshGizmo.h"

#include "../Collision/MeshCollisionEditing.h"
#include "../EditorMeshLog.h"
#include "../Sockets/MeshSocketEditing.h"
#include "StaticMeshShapes.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>

namespace rocks::editor {

namespace static_mesh_gizmo_file {

namespace {

// UE FStaticMeshEditorViewportClient::BeginManipulation의 제목이다.
StringView DragTitle(EditorViewportGizmoMode mode, bool sockets) noexcept {
    switch (mode) {
    case EditorViewportGizmoMode::Rotate:
        return sockets ? StringView("Rotate Socket") : StringView("Rotate Collision");
    case EditorViewportGizmoMode::Scale:
        return "Scale Collision";
    case EditorViewportGizmoMode::Translate:
    case EditorViewportGizmoMode::Select:
        break;
    }

    return sockets ? StringView("Translate Socket") : StringView("Translate Collision");
}

bool IsStill(const EditorViewportGizmoDelta& delta) noexcept {
    return delta.translation == Vec3d() && delta.rotation == Quatd::Identity() &&
           delta.scale == Vec3d(1.0, 1.0, 1.0);
}

EditorViewportGizmoFrame FrameOf(const Transform& pose) noexcept {
    return {.origin = pose.translation,
            .axisX = pose.rotation.GetAxisX(),
            .axisY = pose.rotation.GetAxisY(),
            .axisZ = pose.rotation.GetAxisZ()};
}

} // namespace

} // namespace static_mesh_gizmo_file

using namespace static_mesh_gizmo_file;

StaticMeshGizmo::StaticMeshGizmo(Allocator& allocator) noexcept
    : allocator_(allocator), startSockets_(allocator), dragShapes_(allocator),
      startCollision_(allocator), nextSockets_(allocator), originalSockets_(allocator),
      originalShapes_(allocator) {
}

StaticMeshGizmo::~StaticMeshGizmo() noexcept {
    Release();
}

void StaticMeshGizmo::Start(const StartArgs& args) noexcept {
    args_ = args;
    started_ = true;
}

void StaticMeshGizmo::Release() noexcept {
    if (!started_) {
        return;
    }

    FinishDrag();
    Hide();
    started_ = false;
    args_ = {};
}

// ---- 대상과 틀 ----

StaticMeshGizmo::Target StaticMeshGizmo::CurrentTarget() const noexcept {
    if (!started_) {
        return Target::None;
    }

    if (!args_.sockets->State().Selected().IsEmpty()) {
        return Target::Sockets;
    }

    return args_.collision != nullptr && !args_.collision->State().Selected().IsEmpty()
               ? Target::Shapes
               : Target::None;
}

Optional<EditorViewportGizmoFrame> StaticMeshGizmo::Frame() const noexcept {
    const Target target = CurrentTarget();
    if (target == Target::None) {
        return {};
    }

    args_.shapes->Refresh();
    if (target == Target::Sockets) {
        const uint32 first = args_.sockets->State().Selected()[0];
        const Span<const StaticMeshShapes::Socket> sockets = args_.shapes->Sockets();
        return first < sockets.Size()
                   ? Optional<EditorViewportGizmoFrame>(FrameOf(sockets[first].pose))
                   : Optional<EditorViewportGizmoFrame>();
    }

    const Span<const CollisionShapeRef> selected = args_.collision->State().Selected();
    for (const StaticMeshShapes::Shape& shape : args_.shapes->Shapes()) {
        if (shape.ref == selected[selected.Size() - 1]) {
            return FrameOf(shape.pose);
        }
    }

    return {};
}

Optional<EditorViewportProjection> StaticMeshGizmo::Projection() const noexcept {
    const EditorViewportView& view = args_.viewport->View();
    return EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
}

EditorViewportGizmoState StaticMeshGizmo::StateOf(const EditorViewportGizmoFrame& frame,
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

Result<void> StaticMeshGizmo::Append(const EditorViewportProjection& projection,
                                     double boundsRadius, SceneViewElements& out) noexcept {
    visible_ = true;
    boundsRadius_ = boundsRadius;
    // 끄는 중에도 카메라는 바뀐다(휠).
    UpdateGuide();
    const Optional<EditorViewportGizmoFrame> frame = Frame();
    return frame.HasValue()
               ? AppendEditorViewportGizmo(
                     projection, StateOf(frame.Value(), args_.viewport->View().DpiScale()), out)
               : Result<void>::Success();
}

void StaticMeshGizmo::Hide() noexcept {
    visible_ = false;
    hovered_ = EditorViewportGizmoPart::None;
    UpdateGuide();
}

void StaticMeshGizmo::UpdateGuide() noexcept {
    if (!started_) {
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

void StaticMeshGizmo::Redraw() noexcept {
    args_.viewport->View().RequestRedraw();
}

// ---- 모드 ----

bool StaticMeshGizmo::IsModeActive(EditorViewportGizmoMode mode) const noexcept {
    return CurrentTarget() != Target::None && mode == mode_;
}

bool StaticMeshGizmo::CanSetMode(EditorViewportGizmoMode mode) const noexcept {
    const Target target = CurrentTarget();
    return !drag_.IsActive() && target != Target::None &&
           (target != Target::Sockets || mode != EditorViewportGizmoMode::Scale);
}

void StaticMeshGizmo::SetMode(EditorViewportGizmoMode mode) noexcept {
    if (!CanSetMode(mode) || mode == mode_) {
        return;
    }

    mode_ = mode;
    // 다음 움직임이 새 모양에서 다시 정한다.
    SetHovered(EditorViewportGizmoPart::None);
    Redraw();
}

bool StaticMeshGizmo::CanCycleMode() const noexcept {
    return !drag_.IsActive() && CurrentTarget() != Target::None;
}

void StaticMeshGizmo::CycleMode() noexcept {
    switch (mode_) {
    case EditorViewportGizmoMode::Translate:
        SetMode(EditorViewportGizmoMode::Rotate);
        return;
    case EditorViewportGizmoMode::Rotate:
        SetMode(CanSetMode(EditorViewportGizmoMode::Scale) ? EditorViewportGizmoMode::Scale
                                                           : EditorViewportGizmoMode::Translate);
        return;
    case EditorViewportGizmoMode::Scale:
        SetMode(EditorViewportGizmoMode::Translate);
        return;
    case EditorViewportGizmoMode::Select:
        return;
    }
}

void StaticMeshGizmo::OnSocketsPicked() noexcept {
    if (mode_ == EditorViewportGizmoMode::Select || mode_ == EditorViewportGizmoMode::Scale) {
        SetMode(EditorViewportGizmoMode::Translate);
    }
}

void StaticMeshGizmo::OnShapePicked() noexcept {
    if (mode_ == EditorViewportGizmoMode::Select) {
        SetMode(EditorViewportGizmoMode::Translate);
    }
}

void StaticMeshGizmo::OnTargetChanged() noexcept {
    if (!drag_.IsActive()) {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

// ---- 끌기 ----

bool StaticMeshGizmo::OnPress(const EditorViewportPointer& pointer) noexcept {
    if (!visible_ || drag_.IsActive() || args_.document->IsReadOnly()) {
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
        !drag_.Begin(projection.Value(), state, part, pointer.pixel)) {
        return false;
    }

    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(part);
    dragged_ = CurrentTarget();
    duplicates_ = pointer.modifiers.alt && mode == EditorViewportGizmoMode::Translate;
    if (auto taken = TakeStart(); !taken) {
        Log::Warning(LogEditorMesh, "The gizmo could not read the selection ({Error})",
                     ErrorCodeName(taken.Error()));
        FinishDrag();
        return false;
    }

    CommandHeader header;
    header.document = args_.document->Id();
    const CommandResult begun =
        args_.commands->BeginTransaction(header, DragTitle(mode, dragged_ == Target::Sockets));
    if (!begun.IsSuccess()) {
        Log::Warning(LogEditorMesh, "The gizmo could not start an edit ({Status}, {Issue})",
                     CommandStatusName(begun.status), CommandIssueName(begun.issue));
        FinishDrag();
        return false;
    }

    transaction_ = begun.transactionId;
    revision_ = args_.document->Revision();
    UpdateGuide();
    Redraw();
    return true;
}

Result<void> StaticMeshGizmo::TakeStart() noexcept {
    if (dragged_ == Target::Sockets) {
        return args_.sockets->ReadPoses(startSockets_);
    }

    dragShapes_.Clear();
    if (auto copied = dragShapes_.TryAppend(args_.collision->State().Selected()); !copied) {
        return copied;
    }

    return args_.collision->ReadCollision(startCollision_);
}

Result<void> StaticMeshGizmo::Duplicate() noexcept {
    const bool sockets = dragged_ == Target::Sockets;
    originalSockets_.Clear();
    originalShapes_.Clear();
    Result<void> done = sockets ? originalSockets_.TryAppend(args_.sockets->State().Selected())
                                : originalShapes_.TryAppend(args_.collision->State().Selected());
    if (done) {
        done = sockets ? args_.sockets->DuplicateSelected()
                       : args_.collision->DuplicateSelected(Vec3d());
        duplicated_ = done.IsOk();
    }

    return done ? TakeStart() : Move(done);
}

Result<void> StaticMeshGizmo::Apply(const EditorViewportGizmoDelta& delta) noexcept {
    const EditorViewportGizmoMode mode = EditorViewportGizmoModeOf(drag_.Part());
    return dragged_ == Target::Sockets ? ApplyToSockets(mode, delta) : ApplyToShapes(mode, delta);
}

Result<void> StaticMeshGizmo::ApplyToSockets(EditorViewportGizmoMode mode,
                                             const EditorViewportGizmoDelta& delta) noexcept {
    nextSockets_.Clear();
    for (const SocketPose& start : startSockets_) {
        SocketPose next = start;
        if (mode == EditorViewportGizmoMode::Translate) {
            next.location = start.location + delta.translation;
        } else if (delta.rotation != Quatd::Identity()) {
            next.rotation = TurnSocket(start, delta.rotation).ValueOr(start.rotation);
        }

        if (auto added = nextSockets_.TryPushBack(next); !added) {
            return added;
        }
    }

    return args_.sockets->SetPoses(nextSockets_.View(), DragTitle(mode, true));
}

Result<void> StaticMeshGizmo::ApplyToShapes(EditorViewportGizmoMode mode,
                                            const EditorViewportGizmoDelta& delta) noexcept {
    const auto move = [this, mode, &delta](SimpleCollision& collision) noexcept -> Result<bool> {
        bool changed = false;
        for (const CollisionShapeRef& shape : dragShapes_) {
            // 구는 방향이 없다. 구만 돌리면 바꾼 것이 없어 기록도 남지 않는다.
            if (mode == EditorViewportGizmoMode::Rotate &&
                shape.kind == SimpleCollisionShapeKind::Sphere) {
                continue;
            }

            if (!RestoreCollisionShape(collision, startCollision_, shape)) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            bool applied = false;
            if (mode == EditorViewportGizmoMode::Scale) {
                applied = ScaleCollisionShape(collision, shape, delta.scale - Vec3d(1.0, 1.0, 1.0),
                                              boundsRadius_);
            } else {
                // 방금 되돌린 형상이라 늘 있다.
                Transform pose = CollisionShapeTransform(collision, shape).ValueOr(Transform());
                if (mode == EditorViewportGizmoMode::Rotate) {
                    pose.rotation = delta.rotation * pose.rotation;
                } else {
                    pose.translation = pose.translation + delta.translation;
                }

                applied = SetCollisionShapeTransform(collision, shape, pose);
            }

            if (!applied) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            changed = true;
        }

        return Result<bool>::Success(changed);
    };
    return args_.collision->EditCollision(
        DragTitle(mode, false), Delegate<Result<bool>(SimpleCollision&)>::CreateLambda(move));
}

void StaticMeshGizmo::Step(const Vec2d& pixel) noexcept {
    if (args_.document->Revision() != revision_) {
        // 다른 쪽이 고친 메시에 시작할 때의 값을 덮어쓰지 않는다.
        FinishDrag();
        return;
    }

    const EditorViewportGizmoDelta delta = drag_.Update(pixel, args_.viewport->CurrentSnap());
    if (!moved_ && IsStill(delta)) {
        return;
    }

    Result<void> applied = Result<void>::Success();
    if (duplicates_ && !duplicated_) {
        applied = Duplicate();
    }

    if (applied) {
        applied = Apply(delta);
    }

    if (!applied) {
        // 화면 알림은 편집이 했다. 편집까지 가지 못한 실패(값 읽기·할당)도 까닭이 남게 여기서
        // 적는다. 여기서 끝내므로 뒤의 걸음이 다시 실패하지 않는다.
        Log::Warning(LogEditorMesh, "The gizmo stopped its drag and restored the mesh ({Error})",
                     ErrorCodeName(applied.Error()));
        FinishDrag(false);
        return;
    }

    moved_ = true;
    revision_ = args_.document->Revision();
    UpdateGuide();
    Redraw();
}

void StaticMeshGizmo::OnDrag(const EditorViewportPointer& pointer) noexcept {
    if (drag_.IsActive()) {
        Step(pointer.pixel);
    }
}

void StaticMeshGizmo::OnRelease(const EditorViewportPointer& pointer) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    Step(pointer.pixel);
    FinishDrag();
    UpdateHover(pointer);
}

void StaticMeshGizmo::OnPressLost() noexcept {
    FinishDrag();
    SetHovered(EditorViewportGizmoPart::None);
}

void StaticMeshGizmo::CloseTransaction(bool keep) noexcept {
    CommandHeader header;
    header.document = args_.document->Id();
    header.transactionId = transaction_;
    transaction_ = 0;
    const auto warn = [](const CommandResult& result, const char* action) noexcept {
        if (!result.IsSuccess()) {
            Log::Warning(LogEditorMesh, "The gizmo could not {Action} its edit ({Status}, {Issue})",
                         action, CommandStatusName(result.status), CommandIssueName(result.issue));
        }

        return result.IsSuccess();
    };
    if (!keep && warn(args_.commands->CancelTransaction(header), "cancel")) {
        return;
    }

    // 취소가 거절됐어도 연 채로 두지 않는다(남으면 뒤의 편집이 모두 그 안으로 들어간다).
    (void)warn(args_.commands->EndTransaction(header), "end");
}

void StaticMeshGizmo::FinishDrag(bool keep) noexcept {
    if (!drag_.IsActive()) {
        return;
    }

    drag_.End();
    if (transaction_ != 0) {
        CloseTransaction(keep);
    }

    if (duplicated_ && !keep) {
        SelectOriginals();
    }

    dragged_ = Target::None;
    duplicates_ = false;
    duplicated_ = false;
    moved_ = false;
    startSockets_.Clear();
    dragShapes_.Clear();
    UpdateGuide();
    Redraw();
}

void StaticMeshGizmo::SelectOriginals() noexcept {
    if (dragged_ == Target::Sockets) {
        args_.sockets->State().Select(Move(originalSockets_));
        originalSockets_ = Array<uint32>(allocator_);
    } else {
        args_.collision->State().Select(Move(originalShapes_));
        originalShapes_ = Array<CollisionShapeRef>(allocator_);
    }
}

// ---- 커서 ----

void StaticMeshGizmo::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    if (drag_.IsActive()) {
        return;
    }

    if (pointer.HasValue()) {
        UpdateHover(pointer.Value());
    } else {
        SetHovered(EditorViewportGizmoPart::None);
    }
}

void StaticMeshGizmo::UpdateHover(const EditorViewportPointer& pointer) noexcept {
    EditorViewportGizmoPart part = EditorViewportGizmoPart::None;
    if (visible_ && !args_.document->IsReadOnly()) {
        const Optional<EditorViewportProjection> projection = Projection();
        const Optional<EditorViewportGizmoFrame> frame = Frame();
        if (projection.HasValue() && frame.HasValue()) {
            part = HitTestEditorViewportGizmo(
                projection.Value(), StateOf(frame.Value(), pointer.dpiScale), pointer.pixel);
        }
    }

    SetHovered(part);
}

void StaticMeshGizmo::SetHovered(EditorViewportGizmoPart part) noexcept {
    if (part == hovered_) {
        return;
    }

    hovered_ = part;
    UpdateGuide();
    Redraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
