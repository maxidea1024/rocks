// Polyte 묶음의 메시 만들기(Docs/Design/Terrain 16.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPolyteGrid.h"
#include "TerrainPolyteWriter.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MeshSource/MeshSource.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>

namespace rocks {

namespace {

bool HasPolyteCell(Span<const TerrainPolyteSource> sources, IntVec2 cell) noexcept {
    for (const TerrainPolyteSource& source : sources) {
        if (source.cell == cell) {
            return true;
        }
    }

    return false;
}

// 같은 묶음에 이웃이 없는 변이다. 다른 묶음이나 다른 proxy와 맞닿은 변도 든다.
TerrainPolyteSkirtSides FindPolyteSkirtSides(const TerrainPolyteSettings& settings,
                                             Span<const TerrainPolyteSource> sources,
                                             IntVec2 cell) noexcept {
    TerrainPolyteSkirtSides sides;
    if (settings.hasSkirt) {
        sides.minX = !HasPolyteCell(sources, cell - IntVec2(1, 0));
        sides.maxX = !HasPolyteCell(sources, cell + IntVec2(1, 0));
        sides.minY = !HasPolyteCell(sources, cell - IntVec2(0, 1));
        sides.maxY = !HasPolyteCell(sources, cell + IntVec2(0, 1));
    }

    return sides;
}

bool HasPolyteCells(const TerrainPolyteGrid& grid) noexcept {
    const int32 countX = static_cast<int32>(grid.LinesX().Size());
    const int32 countY = static_cast<int32>(grid.LinesY().Size());
    for (int32 y = 0; y < countY; ++y) {
        for (int32 x = 0; x < countX; ++x) {
            if (!grid.LinesX()[x].startsCell || !grid.LinesY()[y].startsCell) {
                continue;
            }

            const uint8 weights[TerrainPolyteCellShape::CornerCount] = {
                grid.HoleWeight(x, y), grid.HoleWeight(x, y + 1), grid.HoleWeight(x + 1, y + 1),
                grid.HoleWeight(x + 1, y)};
            if (TerrainPolyteCellShape::Cut(weights).PointCount() != 0) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<bool> TerrainPolyteMesh::HasSurface(const TerrainPolyteSettings& settings,
                                           Span<const TerrainPolyteSource> sources) noexcept {
    if (auto valid = ValidateTerrainPolyteSources(settings, sources); !valid) {
        return Result<bool>::Failure(valid.Error());
    }

    TerrainPolyteGrid grid(TerrainAllocator());
    for (const TerrainPolyteSource& source : sources) {
        if (source.HoleWeights().IsEmpty()) {
            return Result<bool>::Success(true);
        }

        if (auto loaded = grid.Load(settings, source, {}); !loaded) {
            return Result<bool>::Failure(loaded.Error());
        }

        if (HasPolyteCells(grid)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> TerrainPolyteMesh::Build(const TerrainPolyteSettings& settings,
                                      Span<const TerrainPolyteSource> sources,
                                      MeshSource& mesh) noexcept {
    if (mesh.Count(MeshElement::Vertex) != 0 || mesh.Count(MeshElement::PolygonGroup) != 0 ||
        mesh.AttributeCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateTerrainPolyteSources(settings, sources); !valid) {
        return valid;
    }

    TerrainPolyteWriter writer(mesh);
    if (auto begun = writer.Begin(); !begun) {
        return begun;
    }

    const int32 componentSizeQuads = sources[0].data->componentSizeQuads;
    const IntVec2 origin = TerrainPolyteGroups::OriginQuads(sources[0].cell, componentSizeQuads);
    TerrainPolyteGrid grid(mesh.GetAllocator());
    String slotName(mesh.GetAllocator());
    for (const TerrainPolyteSource& source : sources) {
        if (auto loaded =
                grid.Load(settings, source, FindPolyteSkirtSides(settings, sources, source.cell));
            !loaded) {
            return loaded;
        }

        if (auto named = SlotName(source.cell, slotName); !named) {
            return named;
        }

        const IntVec2 sectionBase = source.cell * componentSizeQuads;
        if (auto added =
                writer.AddComponent(grid, slotName.View(), sectionBase - origin, sectionBase);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPolyteMesh::SlotName(IntVec2 cell, String& out) noexcept {
    auto text = TryFormat(out.GetAllocator(), "Component_{}_{}", cell.x, cell.y);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    out = Move(text.Value());
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
