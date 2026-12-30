#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Paint/TerrainPaintingRestriction.h>

namespace rocks {

class TerrainLayerWeights;
class TerrainWorldEdit;
class World;

// 칠 제한이 막은 component들이다(Docs/Design/Terrain 8.10.2절). 막힌 component는 그 edit layer에 이
// 칠 layer의 평면이 없으므로 가진 정점의 값이 모두 0이다. 그 정점들을 되돌리면 막힌 component에
// 평면이 생기지 않고, 칸 경계에서 이웃과 값이 갈라지지도 않는다.
//
// 사용 예:
//   auto blocked = TerrainPaintBlock::Find(world, edit, layerGuid, grass, restriction);
//   blocked.Value().Restore(edit, weights); // 값을 고친 뒤, Write 전에
class TerrainPaintBlock final {
public:
    // edit가 빌린 component 가운데 막힌 것을 찾는다. 오류: 주인을 읽지 못한 오류, 할당 실패.
    static Result<TerrainPaintBlock> Find(World& world, const TerrainWorldEdit& edit,
                                          const Guid& layerGuid, const AssetId& layerInfo,
                                          TerrainPaintingRestriction restriction) noexcept;

    bool IsEmpty() const noexcept {
        return keys_.IsEmpty();
    }

    // 막힌 component의 정점(경계 포함)을 읽은 때의 값으로 되돌린다.
    void Restore(const TerrainWorldEdit& edit, TerrainLayerWeights& weights) const noexcept;

private:
    TerrainPaintBlock() noexcept = default;

    // 막힌 칸들이다.
    Array<IntVec2> keys_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
