#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTool.h"

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 지형에 component를 더하는 도구다(Docs/Design/Terrain 7.9.4절 — UE FLandscapeToolAddComponent).
// 붓이 지나간 빈 칸 가운데 지금 지형에서 이어지고 한 변의 상한을 넘지 않는 칸을 더한다. 붓 아래의
// 칸을 더할 수 있으면 초록, 없으면 빨강 테두리로 보인다.
class TerrainAddTool final : public TerrainTool {
public:
    TerrainToolKind Kind() const noexcept override {
        return TerrainToolKind::Add;
    }

    StringView TransactionTitle() const noexcept override;

    bool ChangesTerrain() const noexcept override {
        return true;
    }

    TerrainToolDisplay Display() const noexcept override {
        return {};
    }

    bool ShowsBrushComponents() const noexcept override {
        return false;
    }

    Optional<TerrainToolHit> Locate(TerrainToolTarget& target,
                                    const Ray<double>& ray) noexcept override;
    Result<void> Begin(TerrainToolTarget& target, const TerrainToolHit& hit) noexcept override;
    Result<void> Apply(TerrainToolTarget& target, TerrainToolTransaction& transaction,
                       Span<const IntVec2> keys) noexcept override;
    Result<void> End(TerrainToolTarget& target,
                     TerrainToolTransaction& transaction) noexcept override;
    void Cancel(TerrainToolTarget& target) noexcept override;
    Result<void> AppendElements(TerrainToolTarget& target, Span<const IntVec2> keys,
                                editor::SceneViewElements& elements) noexcept override;

    // keys 가운데 더할 수 있는 칸을 만들 수 있는 순서로 out에 담는다(먼저 비운다). 앞에 담은 칸에
    // 이어지는 칸도 든다. 오류: 할당 실패 OutOfMemory(out은 빈다).
    static Result<void> FindAddableCells(const TerrainToolTarget& target, Span<const IntVec2> keys,
                                         Array<IntVec2>& out) noexcept;

private:
    Array<IntVec2> cells_{TerrainAllocator()};
    Array<ObjectHandle> added_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
