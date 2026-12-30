#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTool.h"

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component를 고르는 도구다(Docs/Design/Terrain 7.9.4절 — UE FLandscapeToolSelect). 누른 자리의
// component가 골라져 있었으면 그 누름 동안 빼고, 아니면 더한다.
class TerrainSelectTool final : public TerrainTool {
public:
    TerrainToolKind Kind() const noexcept override {
        return TerrainToolKind::Select;
    }

    StringView TransactionTitle() const noexcept override;

    bool ChangesTerrain() const noexcept override {
        return false;
    }

    TerrainToolDisplay Display() const noexcept override {
        return {.showComponents = true};
    }

    bool ShowsBrushComponents() const noexcept override {
        return true;
    }

    Optional<TerrainToolHit> Locate(TerrainToolTarget& target,
                                    const Ray<double>& ray) noexcept override;
    Result<void> Begin(TerrainToolTarget& target, const TerrainToolHit& hit) noexcept override;
    Result<void> Apply(TerrainToolTarget& target, TerrainToolTransaction& transaction,
                       Span<const IntVec2> keys) noexcept override;
    Result<void> End(TerrainToolTarget& target,
                     TerrainToolTransaction& transaction) noexcept override;
    void Cancel(TerrainToolTarget& target) noexcept override;

    // 고른 component를 모두 놓는다(대상 기록부의 undo 하나). 고른 것이 없으면 아무 일도 없다.
    // 오류(선택은 그대로다): 다른 Transaction이 열려 있으면 Busy, 할당 실패 OutOfMemory.
    static Result<void> Clear(TerrainToolTarget& target) noexcept;

private:
    // 누르기 전에 고른 component다.
    Array<ObjectHandle> before_{TerrainAllocator()};
    Array<ObjectHandle> found_{TerrainAllocator()};
    bool isRemoving_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
