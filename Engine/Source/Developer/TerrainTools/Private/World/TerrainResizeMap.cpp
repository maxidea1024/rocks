// 크기를 바꾼 지형과 옛 지형의 대응(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainEditDataInternal.h"
#include "TerrainResizeMap.h"
#include "TerrainVertexSource.h"

namespace rocks {

namespace {

// 두 지형의 가운데를 맞춘 첫 정점의 차이다. 홀수로 남으면 늘 앞쪽으로 치우친다.
int32 ResizeCenterOffset(int32 oldQuads, int32 newQuads) noexcept {
    constexpr int32 Sides = 2;
    return static_cast<int32>(TerrainEditFloorDiv(oldQuads - newQuads, Sides));
}

int32 ResizeScaledVertex(int32 vertex, int32 oldQuads, int32 newQuads) noexcept {
    return static_cast<int32>(TerrainEditFloorDiv(static_cast<int64>(vertex) * oldQuads, newQuads));
}

int32 ResizeScaledRemainder(int32 vertex, int32 oldQuads, int32 newQuads) noexcept {
    const int64 position = static_cast<int64>(vertex) * oldQuads;
    return static_cast<int32>(position - TerrainEditFloorDiv(position, newQuads) * newQuads);
}

} // namespace

TerrainResizeMap TerrainResizeMap::Of(const TerrainSizing& current, IntVec2 minKey,
                                      const TerrainResize& resize) noexcept {
    TerrainResizeMap map;
    map.next = resize.Apply(current);
    map.oldQuads = current.ComponentSizeQuads();
    map.resamples = resize.mode == TerrainResizeMode::Resample;
    if (map.resamples) {
        map.minKey = minKey;
        return map;
    }

    map.offset = IntVec2(
        minKey.x * map.oldQuads + ResizeCenterOffset(current.QuadCountX(), map.next.QuadCountX()),
        minKey.y * map.oldQuads + ResizeCenterOffset(current.QuadCountY(), map.next.QuadCountY()));
    return map;
}

IntVec2 TerrainResizeMap::OldVertex(IntVec2 vertex) const noexcept {
    if (!resamples) {
        return IntVec2(offset.x + vertex.x, offset.y + vertex.y);
    }

    const int32 quads = next.ComponentSizeQuads();
    return IntVec2(ResizeScaledVertex(vertex.x, oldQuads, quads),
                   ResizeScaledVertex(vertex.y, oldQuads, quads));
}

IntVec2 TerrainResizeMap::Remainder(IntVec2 vertex) const noexcept {
    if (!resamples) {
        return IntVec2();
    }

    const int32 quads = next.ComponentSizeQuads();
    return IntVec2(ResizeScaledRemainder(vertex.x, oldQuads, quads),
                   ResizeScaledRemainder(vertex.y, oldQuads, quads));
}

bool TerrainResizeMap::KeepsCell(IntVec2 key, const TerrainVertexSource& source) const noexcept {
    const int32 quads = next.ComponentSizeQuads();
    const IntVec2 low = OldVertex(IntVec2(key.x * quads, key.y * quads));
    const IntVec2 high = OldVertex(IntVec2((key.x + 1) * quads, (key.y + 1) * quads));
    // 경계에 닿기만 하는 옛 칸은 겹치지 않는다.
    const int32 lastX = static_cast<int32>(TerrainEditFloorDiv(high.x - 1, oldQuads));
    const int32 lastY = static_cast<int32>(TerrainEditFloorDiv(high.y - 1, oldQuads));
    for (int32 y = static_cast<int32>(TerrainEditFloorDiv(low.y, oldQuads)); y <= lastY; ++y) {
        for (int32 x = static_cast<int32>(TerrainEditFloorDiv(low.x, oldQuads)); x <= lastX; ++x) {
            if (source.HasCell(IntVec2(x, y))) {
                return true;
            }
        }
    }

    return false;
}

Result<void> TerrainResizeMap::Cells(const TerrainVertexSource& source,
                                     Array<IntVec2>& out) const noexcept {
    out.Clear();
    for (int32 y = 0; y < next.componentCountY; ++y) {
        for (int32 x = 0; x < next.componentCountX; ++x) {
            const IntVec2 key(minKey.x + x, minKey.y + y);
            if (!KeepsCell(key, source)) {
                continue;
            }

            if (auto added = out.TryPushBack(key); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
