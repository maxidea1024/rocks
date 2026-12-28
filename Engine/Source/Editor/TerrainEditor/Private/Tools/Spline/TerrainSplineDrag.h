#pragma once

#include "TerrainSplineHandles.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineIndices.h>

namespace rocks {

class TerrainSplineEditing;
class TerrainToolTarget;

namespace editor {

class EditorViewportProjection;

} // namespace editor

// 고른 spline 점을 gizmo로 옮기고 돌리고 복제하며, 접선 손잡이를 끈다(Docs/Design/Terrain 8.12.5절
// — UE FEdModeTool_LandscapeSplines::InputDelta). 끄는 동안 레벨은 그대로고 화면에만 미리보기가
// 보인다(TerrainSplinesComponent::PreviewForTool). 놓을 때 undo 하나로 한 번에 쓴다.
//
// - 옮기기와 돌리기: 고른 점 모두다. 돌리기는 점마다 그 자리에서 돈다.
// - Alt + 옮기기(점 하나만 골랐을 때): 원래 점은 두고, 끈 쪽의 segment를 나누거나 끝에서 새 점을
//   잇는다.
//
// 사용 예:
//   viewport가 GizmoTarget으로 부른다. 접선은 편집 모드가 부른다:
//   if (drag.BeginTangent(projection, handle, pixel)) {
//       drag.DragTangent(pixel);   // 움직일 때마다
//       drag.End();                // 되돌리려면 Cancel()
//   }
//
// 수명: 둘을 빌린다. 게임 스레드 전용이다.
class TerrainSplineDrag final : public editor::EditorViewportGizmoTarget {
public:
    // Alt로 끌 때 방향을 정하기 전에 모으는 걸음의 수다(UE MaxDuplicationDelay). 처음의 떨림으로
    // 방향이 정해지지 않는다.
    static constexpr int32 CopyDelaySteps = 3;
    // 돌린 점의 pitch와 roll의 한계(도)다(UE).
    static constexpr double MaxTilt = 85.0;
    // 접선 길이는 0이 되거나 부호가 바뀌지 않는다. 그 자리에서 이 길이로 멈춘다(UE SMALL_NUMBER).
    static constexpr float MinTangent = 1.0e-8f;

    TerrainSplineDrag(TerrainToolTarget& target, TerrainSplineEditing& editing) noexcept;

    TerrainSplineDrag(const TerrainSplineDrag&) = delete;
    TerrainSplineDrag& operator=(const TerrainSplineDrag&) = delete;

    // 끌거나 끝내서 화면이 바뀌었을 때 부를 콜백이다.
    void SetOnMoved(Delegate<void()>&& callback) noexcept {
        onMoved_ = Move(callback);
    }

    bool IsDragging() const noexcept {
        return kind_ != Kind::None;
    }
    // 끄는 동안의 값이다. 끌지 않으면 null이다.
    const TerrainSplineEdit* Edited() const noexcept {
        return IsDragging() && edit_ ? &*edit_ : nullptr;
    }
    // Edited()에서 고른 것이다.
    const TerrainSplineIndices& Chosen() const noexcept {
        return chosen_;
    }
    // 끄는 접선 손잡이다. 아니면 null이다. 자리는 누른 때의 것이다.
    const TerrainSplineHandle* GrabbedHandle() const noexcept {
        return kind_ == Kind::Tangent ? &handle_ : nullptr;
    }

    // handle을 pixel에서 끌기 시작한다. 거짓이면 끌지 않는다(접선이 눈과 나란함, 다른 편집이 열림).
    bool BeginTangent(const editor::EditorViewportProjection& projection,
                      const TerrainSplineHandle& handle, const Vec2d& pixel) noexcept;
    void DragTangent(const Vec2d& pixel) noexcept;

    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 크기 부위는 없다(UE).
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    // 접선 끌기도 이것으로 끝낸다.
    void End() noexcept override;
    // 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    enum class Kind : uint8 {
        None,
        // 옮기거나 돌린다.
        Transform,
        Copy,
        Tangent
    };

    // Alt로 끈 방향이 정한 일이다.
    enum class CopyPlan : uint8 {
        Waiting,
        // copySegment_를 나눈다.
        Split,
        // 새 점을 잇는다.
        Extend
    };

    // 대상의 spline을 읽고 끌기를 시작한다. 고른 것이 없거나 다른 편집이 열려 있으면 거짓이다.
    bool Start(Kind kind) noexcept;
    void Shift(const Vec3d& moved) noexcept;
    void Turn(const Quatd& turned) noexcept;
    // moved(spline 좌표)만큼 끈 복제를 처음 값에서 다시 만든다.
    bool Copy(const Vec3d& moved) noexcept;
    void PlanCopy(const TerrainSplineEdit& edit, uint32 point, const Vec3d& moved) noexcept;
    // 지금 값을 화면에 보인다. 보이지 못하면 Warning이고 끌기는 이어진다.
    void ShowPreview() noexcept;
    void HidePreview() noexcept;
    void Reset() noexcept;
    ObjectHandle Component() const noexcept;

    TerrainToolTarget& target_;
    TerrainSplineEditing& editing_;
    Delegate<void()> onMoved_;
    Kind kind_ = Kind::None;
    Optional<TerrainSplineEdit> edit_;
    TerrainSplineIndices chosen_;
    // 시작할 때의 점 값이다(chosen_.points와 같은 순서).
    Array<TerrainSplinePointValues> starts_{TerrainAllocator()};
    Mat4d toLocal_ = Mat4d::Identity();
    // 마지막 걸음까지 돌린 회전이다.
    Quatd turned_ = Quatd::Identity();

    // --- 복제
    CopyPlan plan_ = CopyPlan::Waiting;
    int32 steps_ = 0;
    uint32 copySegment_ = 0;

    // --- 접선
    TerrainSplineHandle handle_;
    editor::EditorViewportGizmoDrag pull_;
    float startLength_ = 0.0f;
    // 길이가 양수로만 남는지다: 처음에 양수였거나 끝이 socket에 붙었다. 아니면 음수로만 남는다.
    bool isForwardOnly_ = true;
    // spline 좌표에서 손잡이가 움직이는 방향이다(단위).
    Vec3d forward_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
