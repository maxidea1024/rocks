#include "FoliageGroundChanges.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainHeightsChange.h>

namespace rocks {

namespace {

// 정점 vertex가 든 지형 칸의 번호다. 음수도 내림이다.
int32 GroundKeyOf(int32 vertex, int32 quads) noexcept {
    return vertex >= 0 ? vertex / quads : -((-vertex + quads - 1) / quads);
}

} // namespace

Result<void> FoliageGroundChanges::Add(const TerrainHeightsChange& change,
                                       int32 componentQuads) noexcept {
    usize at = 0;
    while (at < grounds_.Size() && !(grounds_[at].terrain == change.terrainGuid)) {
        ++at;
    }

    if (at == grounds_.Size()) {
        Ground made;
        made.terrain = change.terrainGuid;
        if (auto pushed = grounds_.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }
    }

    Ground& ground = grounds_[at];
    for (const TerrainHeightsArea& area : change.areas) {
        const uint64 x = static_cast<uint32>(GroundKeyOf(area.min.x, componentQuads));
        const uint64 y = static_cast<uint32>(GroundKeyOf(area.min.y, componentQuads));
        const uint64 number = x << 32u | y;
        if (const usize* const known = ground.numbers.Find(number)) {
            TerrainHeightsArea& whole = ground.areas[*known];
            whole.min.x = math::Min(whole.min.x, area.min.x);
            whole.min.y = math::Min(whole.min.y, area.min.y);
            whole.max.x = math::Max(whole.max.x, area.max.x);
            whole.max.y = math::Max(whole.max.y, area.max.y);
            continue;
        }

        if (auto pushed = ground.areas.TryPushBack(area); !pushed) {
            return pushed;
        }

        if (auto added = ground.numbers.Insert(number, ground.areas.Size() - 1); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
