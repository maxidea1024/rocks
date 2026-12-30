#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

class TerrainToolDocument;
class TerrainToolTarget;
struct TerrainBrushSpace;
struct TerrainFileSize;

namespace editor {

class SceneViewElements;
class TransactionScope;

} // namespace editor

// 가져올 높이 파일을 지형 위에 놓는 도구다(Docs/Design/Terrain 8.9.8절 — UE
// FLandscapeToolImportExport). 자리는 도구 문서(TerrainToolSettings::importPosition)의 값이고
// 정점에 맞는다. gizmo는 지형의 X와 Y 이동이고, 끌기 하나가 그 문서의 undo 하나다. 지형은 바꾸지
// 않는다: 편집 모드가 ImportTerrainHeights로 넣는다.
//
// 사용 예:
//   if (gizmo.Touches(image.size)) {
//       ... ImportTerrainHeights(world, guid, layer, image, *gizmo.Placement(), sink) ...
//   }
//
// 수명: document와 target을 빌린다. 게임 스레드 전용이다.
class TerrainImportGizmo final : public editor::EditorViewportGizmoTarget {
public:
    TerrainImportGizmo(TerrainToolDocument& document, TerrainToolTarget& target) noexcept;
    ~TerrainImportGizmo();

    TerrainImportGizmo(const TerrainImportGizmo&) = delete;
    TerrainImportGizmo& operator=(const TerrainImportGizmo&) = delete;

    // 도구 설정대로 놓은 자리다. 지형이나 component가 없으면 비어 있다.
    Optional<TerrainImportPlacement> Placement() const noexcept;
    // size의 파일이 바꿀 component가 하나라도 있는지다.
    bool Touches(const TerrainFileSize& size) const noexcept;

    // gizmo를 끄는 중인지다.
    bool IsDragging() const noexcept {
        return scope_ != nullptr;
    }

    // size의 파일이 덮는 사각형과, 파일 밖으로 나온 지형의 component를 그린다. 지형이 없으면
    // 아무것도 그리지 않는다. 오류: 할당 실패 OutOfMemory.
    Result<void> AppendElements(const TerrainFileSize& size,
                                editor::SceneViewElements& elements) const noexcept;

    // 축은 space와 상관없이 지형의 회전을 따르고, 높이는 그 자리의 지형 높이다. 자리를 보지 않는
    // Resample이면 비어 있다.
    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 이동만 쓴다. Select는 gizmo를 숨긴다.
    editor::EditorViewportGizmoMode
    ModeFor(editor::EditorViewportGizmoMode mode) const noexcept override;
    // 지형 면 위의 이동이다.
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌기 전의 자리로 되돌린다. 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    struct State {
        TerrainImportTransform transform = TerrainImportTransform::Expand;
        // 지형의 최소 모서리에서 센 정점 수다.
        IntVec2 position{};
    };

    Optional<State> Read() const noexcept;
    Optional<TerrainBrushSpace> Space() const noexcept;

    TerrainToolDocument& document_;
    TerrainToolTarget& target_;
    UniquePtr<editor::TransactionScope> scope_;
    // 끌기를 시작한 자리다.
    IntVec2 start_{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
