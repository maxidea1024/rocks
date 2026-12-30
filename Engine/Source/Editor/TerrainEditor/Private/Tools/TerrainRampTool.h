#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <TerrainTools/Sculpt/TerrainRamp.h>

namespace rocks {

class TerrainToolTarget;

namespace editor {

class EditorViewportProjection;
class SceneViewElements;

} // namespace editor

// 경사로의 두 점을 viewport에서 정하는 도구다(Docs/Design/Terrain 8.9.5절 — UE FLandscapeToolRamp).
// 누르면 점을 놓거나 고른 점을 옮기고, 고른 점에는 이동 gizmo가 붙는다. 점은 화면 상태라 undo에
// 남지 않는다. 지형은 바꾸지 않는다: 편집 모드가 MakeRamp의 결과를 AddTerrainRamp로 적용한다.
//
// 사용 예:
//   if (tool.Press(projection, pixel, width)) {
//       tool.Drag(projection, pixel);   // 움직일 때마다
//       tool.Release();                 // 되돌리려면 Cancel()
//   }
//   if (const auto ramp = tool.MakeRamp(width, sideFalloff)) { ... }
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainRampTool final : public editor::EditorViewportGizmoTarget {
public:
    static constexpr int32 MaxPoints = 2;
    // 공이 작게 보여도 이 거리(물리 픽셀) 안은 점을 누른 것이다.
    static constexpr double GrabPixels = 8.0;
    // 누른 자리에서 이만큼(물리 픽셀) 움직여야 끌기다. 점 하나를 놓는 누름이 떨려서 둘이 되지
    // 않는다.
    static constexpr double DragPixels = 4.0;

    explicit TerrainRampTool(TerrainToolTarget& target) noexcept;

    TerrainRampTool(const TerrainRampTool&) = delete;
    TerrainRampTool& operator=(const TerrainRampTool&) = delete;

    // gizmo가 점을 옮기거나 되돌렸을 때 부를 콜백이다. 누름의 끌기는 부른 쪽이 안다.
    void SetOnGizmoMoved(Delegate<void()>&& callback) noexcept {
        onGizmoMoved_ = Move(callback);
    }

    // 놓은 점들이다(정점 좌표와 로컬 높이).
    Span<const Vec3d> Points() const noexcept {
        return Span<const Vec3d>(state_.points, static_cast<usize>(state_.count));
    }
    // 고른 점의 번호다. 점이 있으면 늘 하나를 골라 두었고, 없으면 음수다.
    int32 Selected() const noexcept {
        return state_.selected;
    }

    // 두 점의 XY가 달라 경사로를 만들 수 있는지다.
    bool HasRamp() const noexcept;
    // 두 점을 잇는 경사로다. width는 폭(cm), sideFalloff는 옆으로 이어지는 비율이다. HasRamp가
    // 거짓이거나 대상 지형이 없으면 비어 있다.
    Optional<TerrainRamp> MakeRamp(double width, double sideFalloff) const noexcept;

    // 점을 모두 지운다. 하던 끌기도 끝난다.
    void Clear() noexcept;

    // pixel 아래에 보이는 점의 번호다. 둘이 겹치면 카메라에 가까운 쪽이고, 없으면 비어 있다.
    Optional<int32> FindPoint(const editor::EditorViewportProjection& projection,
                              const Vec2d& pixel, double width) const noexcept;

    // 점 위면 그 점을 고른다. 아니면 지형 표면에 점을 더하거나(둘보다 적을 때) 고른 점을 옮긴다.
    // 참이면 끌기가 시작된다. 점도 지형도 아니면 거짓이다.
    bool Press(const editor::EditorViewportProjection& projection, const Vec2d& pixel,
               double width) noexcept;
    // 고른 점이 지형 표면을 따라온다. 점이 하나면 두 번째 점이 생겨 따라온다(UE). 지형을 벗어나면
    // 마지막 자리에 남는다.
    void Drag(const editor::EditorViewportProjection& projection, const Vec2d& pixel) noexcept;
    void Release() noexcept;

    // 누름이나 gizmo로 끄는 중인지다.
    bool IsDragging() const noexcept {
        return drag_ != DragKind::None;
    }

    // 고른 점을 그 자리의 지형 높이로 내린다. 둘레의 네 정점이 모두 있고 끌지 않을 때만 한다.
    // 옮겼으면 참이다.
    bool SnapSelected() noexcept;

    // 점과 경사로의 테두리를 그린다. 오류: 할당 실패 OutOfMemory.
    Result<void> AppendElements(double width, double sideFalloff,
                                editor::SceneViewElements& elements) const noexcept;

    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 이동만 쓴다.
    editor::EditorViewportGizmoMode
    ModeFor(editor::EditorViewportGizmoMode mode) const noexcept override;
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌기 전의 점들로 되돌린다(누름의 끌기도 같다). 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    enum class DragKind : uint8 {
        None,
        Pointer,
        Gizmo
    };

    struct State {
        Vec3d points[MaxPoints]{};
        int32 count = 0;
        int32 selected = -1;
    };

    // pixel 아래의 지형 표면이다(정점 좌표와 로컬 높이).
    Optional<Vec3d> HitSurface(const editor::EditorViewportProjection& projection,
                               const Vec2d& pixel) noexcept;

    TerrainToolTarget& target_;
    State state_;
    // 끌기를 시작하기 전의 점들이다.
    State start_;
    DragKind drag_ = DragKind::None;
    Delegate<void()> onGizmoMoved_;
    Vec2d pressPixel_{};
    // 누른 뒤 DragPixels보다 움직였다.
    bool hasMoved_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
