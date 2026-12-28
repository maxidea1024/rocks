#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainRegionToolState.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <TerrainTools/Region/TerrainRegionBox.h>

namespace rocks {

class TerrainToolDocument;
class TerrainToolTarget;
struct TerrainRegionClip;

namespace editor {

class SceneViewElements;
class TransactionScope;

} // namespace editor

// Copy/Paste 도구의 영역 상자를 viewport에서 옮기고, 돌리고, 키우는 gizmo다(Docs/Design/Terrain
// 8.9.7절 — UE ALandscapeGizmoActiveActor). 상자는 도구 문서의 값이고, 끌기 하나가 그 문서의 undo
// 하나다. gizmo는 상자 천장의 가운데에 상자의 축으로 놓인다.
//
// 사용 예:
//   if (gizmo.IsDragging()) { gizmo.Cancel(); }
//   auto drawn = gizmo.AppendElements(clip.Get(), elements);
//
// 수명: document와 target을 빌린다. 게임 스레드 전용이다.
class TerrainRegionGizmo final : public editor::EditorViewportGizmoTarget {
public:
    TerrainRegionGizmo(TerrainToolDocument& document, TerrainToolTarget& target) noexcept;
    ~TerrainRegionGizmo();

    TerrainRegionGizmo(const TerrainRegionGizmo&) = delete;
    TerrainRegionGizmo& operator=(const TerrainRegionGizmo&) = delete;

    // snap이 정하는 간격에 box를 맞춘다. None이면 그대로다. 대상 지형이 없거나 맞추지 못하면 비어
    // 있다.
    Optional<TerrainRegionBox> Snapped(const TerrainRegionBox& box,
                                       TerrainRegionSnap snap) const noexcept;

    bool IsDragging() const noexcept {
        return scope_ != nullptr;
    }

    // 상자와, clip이 있으면 붙일 높이를 그린다. 상자를 놓지 않았으면 아무것도 그리지 않는다. 오류:
    // 할당 실패 OutOfMemory.
    Result<void> AppendElements(const TerrainRegionClip* clip,
                                editor::SceneViewElements& elements) const noexcept;

    // 축은 space와 상관없이 상자의 축이다.
    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    // 이동과 크기는 모두, 회전은 Z만이다. 상자는 기울지 않는다.
    bool AllowsPart(editor::EditorViewportGizmoPart part) const noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌기 전의 상자로 되돌린다. 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    TerrainToolDocument& document_;
    TerrainToolTarget& target_;
    UniquePtr<editor::TransactionScope> scope_;
    // 끌기를 시작한 상자다.
    TerrainRegionBox start_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
