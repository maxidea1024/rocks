#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTool.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainChangeSink;

// component를 지우는 도구다(Docs/Design/Terrain 7.9.4절 — UE FLandscapeToolDeleteComponent). 누를
// 때 고른 component가 있으면 그것을 한 번에 지우고 그 누름에서는 더 지우지 않는다. 없으면 붓이
// 지나간 component를 지운다. 지운 칸의 선택 영역도 비운다(8.9.6절).
class TerrainDeleteTool final : public TerrainTool {
public:
    TerrainToolKind Kind() const noexcept override {
        return TerrainToolKind::Delete;
    }

    StringView TransactionTitle() const noexcept override;

    bool ChangesTerrain() const noexcept override {
        return true;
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

private:
    enum class Mode : uint8 {
        // 붓이 지나간 것을 지운다.
        Brush,
        // 고른 것을 지운다. 첫 Apply가 지운다.
        Selection,
        // 고른 것을 이미 지웠다.
        Done
    };

    Result<void> DeleteSelected(TerrainToolTarget& target,
                                TerrainToolTransaction& transaction) noexcept;
    // components_를 지우고 그 칸의 선택 영역을 비운다(UE). transaction 안에서 부른다.
    Result<void> RemoveFound(TerrainToolTarget& target, TerrainChangeSink& sink) noexcept;

    Array<ObjectHandle> components_{TerrainAllocator()};
    Array<IntVec2> keys_{TerrainAllocator()};
    Mode mode_ = Mode::Brush;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
