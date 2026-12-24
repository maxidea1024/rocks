#pragma once

#include "../Sockets/SocketPose.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportGizmoModes.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <MeshTools/Collision/CollisionEditing.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class EditorPreviewViewport;
class EditorViewportGizmoGuideView;
class EditorViewportProjection;
class MeshCollisionEditing;
class MeshSocketEditing;
class SceneViewElements;
class StaticMeshShapes;

// 정적 메시 viewport에서 고른 소켓이나 충돌 형상을 옮기고 돌리고 키우는 gizmo다(Docs/Design/
// MeshEditor 16.7절 — UE FStaticMeshEditorViewportClient의 widget). 고른 소켓이 있으면 소켓이고
// 없으면 고른 형상이다. 끌기 하나가 실행 취소 하나이고, 값은 끌기를 시작할 때의 값에서 셈한다.
// StaticMeshViewTool이 하나를 갖고 입력과 그리기를 넘긴다. UI 스레드 전용이다.
//
// 사용 예:
//   gizmo.Start({.document = document, .commands = commands, .sockets = sockets, ...});
//   (void)gizmo.Append(projection, boundsRadius, out);   // 프레임마다
//   if (gizmo.OnLeftDown(pointer)) { ... }               // 부위를 잡았다
//   gizmo.Release();
class StaticMeshGizmo final : public EditorViewportGizmoModes {
public:
    // 포인터는 Release까지 산다.
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        MeshSocketEditing* sockets = nullptr;
        // 선택 — 충돌 도구가 없으면 형상을 옮기지 않는다.
        MeshCollisionEditing* collision = nullptr;
        StaticMeshShapes* shapes = nullptr;
        EditorPreviewViewport* viewport = nullptr;
        EditorViewportGizmoGuideView* guide = nullptr;
    };

    explicit StaticMeshGizmo(Allocator& allocator) noexcept;
    ~StaticMeshGizmo() noexcept;

    StaticMeshGizmo(const StaticMeshGizmo&) = delete;
    StaticMeshGizmo& operator=(const StaticMeshGizmo&) = delete;

    void Start(const StartArgs& args) noexcept;
    // 끄는 중이면 지금 값으로 끝내고 빌린 것을 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // gizmo를 out에 더한다. boundsRadius는 그리는 메시의 경계 구 반지름(cm)이고 크기 바꾸기의
    // 단위다. 고른 것이 없으면 아무것도 더하지 않는다. 오류: AppendEditorViewportGizmo의 오류.
    Result<void> Append(const EditorViewportProjection& projection, double boundsRadius,
                        SceneViewElements& out) noexcept;
    // 그리는 메시가 없다. 다음 Append까지 잡히지 않는다.
    void Hide() noexcept;

    // 소켓을 새로 골랐다. 소켓에 쓸 수 없는 모드(Select·Scale)면 Translate로 바꾼다.
    void OnSocketsPicked() noexcept;
    // 형상을 클릭으로 골랐다. Select면 Translate로 바꾼다.
    void OnShapePicked() noexcept;
    // 고른 것이나 메시가 바뀌어 gizmo가 옮겨 갔을 수 있다. 다음 움직임이 가리킨 부위를 다시 정한다.
    void OnTargetChanged() noexcept;

    bool IsDragging() const noexcept {
        return drag_.IsActive();
    }

    EditorViewportGizmoMode Mode() const noexcept {
        return mode_;
    }

    // 커서가 올라간 부위다(시험).
    EditorViewportGizmoPart Hovered() const noexcept {
        return hovered_;
    }

    // 지금 고른 것의 틀이다(없으면 빈 값).
    Optional<EditorViewportGizmoFrame> Frame() const noexcept;

    // --- 입력 --- (EditorViewportInteraction과 같은 뜻이다)
    bool OnLeftDown(const EditorViewportPointer& pointer) noexcept;
    void OnLeftDrag(const EditorViewportPointer& pointer) noexcept;
    void OnLeftUp(const EditorViewportPointer& pointer) noexcept;
    void OnLeftLost() noexcept;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept;

    // --- EditorViewportGizmoModes ---
    bool IsModeActive(EditorViewportGizmoMode mode) const noexcept override;
    bool CanSetMode(EditorViewportGizmoMode mode) const noexcept override;
    void SetMode(EditorViewportGizmoMode mode) noexcept override;
    bool CanCycleMode() const noexcept override;
    void CycleMode() noexcept override;

private:
    // gizmo가 옮기는 것이다.
    enum class Target : uint8 {
        None,
        Sockets,
        Shapes
    };

    Target CurrentTarget() const noexcept;
    Optional<EditorViewportProjection> Projection() const noexcept;
    EditorViewportGizmoState StateOf(const EditorViewportGizmoFrame& frame,
                                     float dpiScale) const noexcept;
    // 바탕이 되는 값을 담는다. 끌기를 시작할 때와 복제한 뒤에 부른다.
    Result<void> TakeStart() noexcept;
    // 고른 것을 제자리에 복제하고 그것을 끌기 시작한다.
    Result<void> Duplicate() noexcept;
    Result<void> Apply(const EditorViewportGizmoDelta& delta) noexcept;
    Result<void> ApplyToSockets(EditorViewportGizmoMode mode,
                                const EditorViewportGizmoDelta& delta) noexcept;
    Result<void> ApplyToShapes(EditorViewportGizmoMode mode,
                               const EditorViewportGizmoDelta& delta) noexcept;
    void Step(const Vec2d& pixel) noexcept;
    // 끌기를 닫는다. keep이 거짓이면 모두 되돌린다. 바꾼 것이 없으면 기록도 없다.
    void FinishDrag(bool keep = true) noexcept;
    void CloseTransaction(bool keep) noexcept;
    // 복제하기 전에 고른 것을 다시 고른다.
    void SelectOriginals() noexcept;
    void UpdateHover(const EditorViewportPointer& pointer) noexcept;
    void SetHovered(EditorViewportGizmoPart part) noexcept;
    void UpdateGuide() noexcept;
    void Redraw() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    bool started_ = false;
    // 메시가 그려져 gizmo도 보일 수 있다.
    bool visible_ = false;
    double boundsRadius_ = 0.0;
    EditorViewportGizmoMode mode_ = EditorViewportGizmoMode::Translate;
    EditorViewportGizmoPart hovered_ = EditorViewportGizmoPart::None;

    EditorViewportGizmoDrag drag_;
    Target dragged_ = Target::None;
    // 끌기를 시작할 때의 값이다.
    Array<SocketPose> startSockets_;
    Array<CollisionShapeRef> dragShapes_;
    SimpleCollision startCollision_;
    // 이번 걸음에 쓸 소켓 값이다.
    Array<SocketPose> nextSockets_;
    // 복제하기 전에 고른 것이다.
    Array<uint32> originalSockets_;
    Array<CollisionShapeRef> originalShapes_;
    // 열린 Transaction이다(0이면 없다).
    uint64 transaction_ = 0;
    // 마지막으로 쓴 뒤의 문서다. 다르면 다른 쪽이 고쳤다.
    uint64 revision_ = 0;
    // 처음 움직일 때 복제한다.
    bool duplicates_ = false;
    bool duplicated_ = false;
    bool moved_ = false;
};

} // namespace rocks::editor
