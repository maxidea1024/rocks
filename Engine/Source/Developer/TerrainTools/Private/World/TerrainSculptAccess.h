#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

class World;

// 지형을 고치는 도구들(TerrainSculptStroke, TerrainHoleStroke, AddTerrainRamp)이 함께 쓰는 앞뒤
// 일이다(Docs/Design/Terrain 8.9.2절).
struct TerrainSculptAccess {
    // 지금 layer를 고칠 수 있는지 본다. 오류: World의 다른 편집이 진행 중이면 Busy, 지형, 주인,
    // layer가 없으면 NotFound, 고칠 수 없는 layer PermissionDenied.
    static Result<void> Check(World& world, const Guid& terrainGuid,
                              const Guid& layerGuid) noexcept;

    // 바뀐 정점(max는 들지 않는다)을 가진 component마다 kind의 병합을 예약한다. 겹친 정점을 가진
    // 이웃도 든다. 지형은 색인에 있어야 한다(계약).
    static Result<void> RequestMerges(World& world, const Guid& terrainGuid, const IntRect& changed,
                                      TerrainMergeKind kind) noexcept;

    // 끝 정점을 넣는 사각형으로 바꾼다. 빈 사각형이 아니어야 한다.
    static TerrainVertexRect Inclusive(const IntRect& rect) noexcept {
        return {rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
