// 새 지형 칸이 이웃과 겹치는 정점의 값을 이어 받기(Docs/Design/Terrain 7.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEdgeValues.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>

namespace rocks {

namespace {

// 칸과 이웃이 함께 갖는 정점들이다. 변이면 한 줄이고 모서리면 하나다.
struct EdgeValuesVertices {
    EdgeValuesVertices(IntVec2 offset, int32 componentSizeQuads) noexcept {
        const usize last = static_cast<usize>(componentSizeQuads);
        const usize verts = last + 1;
        // 칸의 작은 쪽 이웃이면 이웃의 마지막 줄, 큰 쪽 이웃이면 첫 줄이 겹친다.
        const usize cellX = offset.x > 0 ? last : 0;
        const usize cellY = offset.y > 0 ? last : 0;
        const usize besideX = offset.x < 0 ? last : 0;
        const usize besideY = offset.y < 0 ? last : 0;
        cellFirst = cellY * verts + cellX;
        besideFirst = besideY * verts + besideX;
        step = offset.x != 0 ? verts : 1;
        count = offset.x != 0 && offset.y != 0 ? 1 : verts;
    }

    template <class T>
    bool HasOther(Span<const T> beside, T missing) const noexcept {
        for (usize index = 0; !beside.IsEmpty() && index < count; ++index) {
            if (beside[besideFirst + index * step] != missing) {
                return true;
            }
        }

        return false;
    }

    // 이웃에 평면이 없으면 missing을 옮긴다.
    template <class T>
    void Copy(Span<const T> beside, Span<T> cell, T missing) const noexcept {
        for (usize index = 0; index < count; ++index) {
            cell[cellFirst + index * step] =
                beside.IsEmpty() ? missing : beside[besideFirst + index * step];
        }
    }

    usize cellFirst = 0;
    usize besideFirst = 0;
    usize step = 1;
    usize count = 0;
};

} // namespace

Result<void> ContinueTerrainEdgeValues(const TerrainEditLayerData& neighbor, IntVec2 offset,
                                       int32 componentSizeQuads,
                                       TerrainEditLayerData& cell) noexcept {
    constexpr uint16 MissingAlpha = TerrainAlphaCodec::PackedOpaqueAdditive;
    const EdgeValuesVertices vertices(offset, componentSizeQuads);
    if (const Span<const uint16> source = neighbor.heightAlpha.View();
        vertices.HasOther(source, uint16{0})) {
        if (cell.heightAlpha.IsEmpty()) {
            if (auto resized = cell.heightAlpha.TryResize(cell.heights.Size()); !resized) {
                return resized;
            }
        }

        vertices.Copy(source, cell.heightAlpha.View(), uint16{0});
    }

    for (const TerrainEditLayerWeights& source : neighbor.weights) {
        const bool hasWeights = vertices.HasOther(source.weights.View(), uint8{0});
        const bool hasAlpha = vertices.HasOther(source.alpha.View(), MissingAlpha);
        TerrainEditLayerWeights* target = cell.FindWeights(source.layerInfo);
        if (target == nullptr) {
            if (!hasWeights && !hasAlpha) {
                continue;
            }

            auto added = cell.TryAddWeights(source.layerInfo, cell.heights.Size());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            target = added.Value();
        }

        if (target->alpha.IsEmpty() && hasAlpha) {
            if (auto resized = target->alpha.TryResize(cell.heights.Size()); !resized) {
                return resized;
            }

            for (uint16& value : target->alpha) {
                value = MissingAlpha;
            }
        }

        vertices.Copy(source.weights.View(), target->weights.View(), uint8{0});
        if (!target->alpha.IsEmpty()) {
            vertices.Copy(source.alpha.View(), target->alpha.View(), MissingAlpha);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
