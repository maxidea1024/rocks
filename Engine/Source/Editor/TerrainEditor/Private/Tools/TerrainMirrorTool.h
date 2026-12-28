#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <TerrainTools/World/TerrainMirrorValues.h>

namespace rocks {

class TerrainToolDocument;
class TerrainToolTarget;

namespace editor {

class SceneViewElements;
class TransactionScope;

} // namespace editor

// Mirror의 선을 viewport에서 옮기는 도구다(Docs/Design/Terrain 8.9.7절 — UE FLandscapeToolMirror).
// 선의 자리는 도구 문서(TerrainToolSettings::mirrorPoint)의 값이다. gizmo는 선에 수직인 이동 축
// 하나이고, 끌기 하나가 그 문서의 undo 하나다. 지형은 바꾸지 않는다: 편집 모드가 MirrorTerrain으로
// 적용한다.
//
// 사용 예:
//   if (tool.HasLine()) { ... MirrorTerrain(world, guid, layer, values, point, sink) ... }
//   (void)document.SetMirrorPoint(*tool.Center(), "Center Mirror Point");
//
// 수명: document와 target을 빌린다. 게임 스레드 전용이다.
class TerrainMirrorTool final : public editor::EditorViewportGizmoTarget {
public:
    // gizmo가 땅에 묻히지 않게 올리는 거리(cm)다.
    static constexpr double GizmoLift = 1000.0;

    TerrainMirrorTool(TerrainToolDocument& document, TerrainToolTarget& target) noexcept;
    ~TerrainMirrorTool();

    TerrainMirrorTool(const TerrainMirrorTool&) = delete;
    TerrainMirrorTool& operator=(const TerrainMirrorTool&) = delete;

    // 대상 지형의 가운데(정점 좌표)다. 지형이나 component가 없으면 비어 있다.
    Optional<Vec2d> Center() const noexcept;
    // 선이 지형의 안쪽을 지나 적용할 수 있는지다.
    bool HasLine() const noexcept;

    // gizmo를 끄는 중인지다.
    bool IsDragging() const noexcept {
        return scope_ != nullptr;
    }

    // 선 위의 평면을 그린다. 지형이 없으면 아무것도 그리지 않는다. 오류: 할당 실패 OutOfMemory.
    Result<void> AppendElements(editor::SceneViewElements& elements) const noexcept;

    // 축은 space와 상관없이 지형의 회전을 따른다. +에서 −로 옮기는 방식이면 X와 Y가 반대다.
    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 이동만 쓴다. Select는 gizmo를 숨긴다.
    editor::EditorViewportGizmoMode
    ModeFor(editor::EditorViewportGizmoMode mode) const noexcept override;
    // 선에 수직인 축 하나다.
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌기 전의 자리로 되돌린다. 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    struct State {
        Vec2d point;
        TerrainMirrorValues values;
    };

    // 대상 지형에 놓인 평면이다.
    struct Plane {
        Transform frame;
        IntRect extent;
        // 평면 가운데의 로컬 자리다.
        Vec3d center;
        bool splitsX = true;
    };

    Optional<State> Read() const noexcept;
    // 대상 지형의 정점 범위다. 비지 않는다.
    Optional<IntRect> Extent() const noexcept;
    Optional<Plane> MakePlane(const State& state) const noexcept;

    TerrainToolDocument& document_;
    TerrainToolTarget& target_;
    UniquePtr<editor::TransactionScope> scope_;
    // 끌기를 시작한 자리다.
    Vec2d start_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
