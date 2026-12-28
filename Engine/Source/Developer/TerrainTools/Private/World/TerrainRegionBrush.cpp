// 선택 영역을 칠하는 붓(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainStrokeValues.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainRegionBrush.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <World/World.h>

namespace rocks {

namespace {

// 지운 뒤 이보다 작게 남은 값은 0이다. 칠한 만큼 지워도 float의 오차가 남아, 보이지 않는 영역이
// 다른 붓을 막는다.
constexpr float RegionEraseMin = 1.0f / 512.0f;

float RegionErase(float value, float amount) noexcept {
    const float left = value - amount;
    return left < RegionEraseMin ? 0.0f : left;
}

} // namespace

Result<void> EvaluateTerrainRegion(World& world, const Guid& terrainGuid,
                                   const TerrainSculptValues& values,
                                   const TerrainStrokeBrush& brush,
                                   Span<const TerrainBrushPosition> positions,
                                   TerrainRegionChange& change) noexcept {
    change.rect = {};
    change.values.Clear();
    TerrainStrokeValues stroke;
    // 자기 값을 고치므로 mask로 쓰지 않는다.
    if (auto made = stroke.Evaluate(world, terrainGuid, values, brush, positions, false); !made) {
        return made;
    }

    const TerrainBrushValues& amounts = stroke.amounts;
    if (amounts.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<float> region(TerrainAllocator());
    if (auto resized = region.TryResize(amounts.values.Size()); !resized) {
        return resized;
    }

    const TerrainInfo& info = *stroke.space->info;
    const IntVec2 last(amounts.bounds.max.x - 1, amounts.bounds.max.y - 1);
    if (auto read = info.Selection().ReadRegion(amounts.bounds.min, last, region.View()); !read) {
        return read;
    }

    const TerrainBrushPosition& latest = positions[positions.Size() - 1];
    const bool isErasing = latest.isInverted;
    const float strength = values.strength * latest.pressure;
    IntRect changed;
    for (int32 y = amounts.bounds.min.y; y < amounts.bounds.max.y; ++y) {
        for (int32 x = amounts.bounds.min.x; x < amounts.bounds.max.x; ++x) {
            const float amount = amounts.At(x, y) * strength;
            float& value = region[amounts.IndexOf(x, y)];
            if (amount <= 0.0f) {
                continue;
            }

            const float next =
                isErasing ? RegionErase(value, amount) : math::Min(value + amount, 1.0f);
            if (next == value || !TerrainStrokeValues::HasVertex(info, IntVec2(x, y))) {
                continue;
            }

            value = next;
            TerrainStrokeValues::Include(changed, IntVec2(x, y));
        }
    }

    if (changed.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = change.values.TryReserve(static_cast<usize>(changed.Area())); !reserved) {
        return reserved;
    }

    for (int32 y = changed.min.y; y < changed.max.y; ++y) {
        for (int32 x = changed.min.x; x < changed.max.x; ++x) {
            (void)change.values.TryPushBack(region[amounts.IndexOf(x, y)]); // 자리를 확보했다
        }
    }

    change.rect = changed;
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
