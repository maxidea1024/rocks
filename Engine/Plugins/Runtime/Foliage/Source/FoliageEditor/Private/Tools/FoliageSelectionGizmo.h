#pragma once

#include "../Selection/FoliageSelectionExtent.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <FoliageTools/Edit/FoliageInstanceEdit.h>

namespace rocks {

struct FoliageToolContext;

// 고른 식생을 옮기고, 돌리고, 키우는 gizmo다(Docs/Design/Foliage 11.7절). 고른 식생의 원점을 모두
// 감싼 상자의 가운데에 놓인다. Alt를 누르고 끌면 사본을 옮긴다. 끌기 하나가 되돌리기 하나다.
//
// 수명: context를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageSelectionGizmo final : public editor::EditorViewportGizmoTarget {
public:
    explicit FoliageSelectionGizmo(FoliageToolContext& context) noexcept : context_(context) {
    }

    ~FoliageSelectionGizmo();

    FoliageSelectionGizmo(const FoliageSelectionGizmo&) = delete;
    FoliageSelectionGizmo& operator=(const FoliageSelectionGizmo&) = delete;

    bool IsDragging() const noexcept {
        return edit_.HasValue();
    }

    // 식생이 바뀌었다. 자리를 다시 잰다.
    void OnFoliageChanged() noexcept {
        isStale_ = true;
    }

    // 고른 것의 자리다. 바뀐 때만 다시 잰다.
    const FoliageSelectionExtent& Extent() noexcept;

    // 고른 것이 없으면 비움이다. Local이고 하나만 골랐으면 그 식생의 축이고, 아니면 월드의 축이다.
    Optional<editor::EditorViewportGizmoFrame>
    Frame(editor::EditorViewportGizmoSpace space) noexcept override;
    bool Begin(editor::EditorViewportGizmoPart part,
               const editor::EditorViewportModifiers& modifiers) noexcept override;
    bool Apply(const editor::EditorViewportGizmoDelta& delta) noexcept override;
    void End() noexcept override;
    // 끌지 않으면 아무 일도 없다.
    void Cancel() noexcept override;

private:
    // 옮긴 것을 기록한다. 바뀐 것이 있으면 참이다.
    Result<bool> Finish() noexcept;

    FoliageToolContext& context_;
    Optional<FoliageInstanceEdit> edit_;
    FoliageSelectionExtent extent_;
    // 끌기를 시작한 자리와 그 뒤의 이동, 회전이다. 끄는 동안의 자리는 이것으로 정한다. 다시 재면
    // 사본을 옮길 때 원본에 남는다.
    FoliageSelectionExtent start_;
    Vec3d shift_{};
    Quatd turn_ = Quatd::Identity();
    // extent_를 잰 때의 고른 것이다.
    uint64 measuredRevision_ = 0;
    bool isStale_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
