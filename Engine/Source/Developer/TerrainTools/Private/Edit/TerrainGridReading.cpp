// 도구 격자의 읽기(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditHeightReader.h"
#include "TerrainEditWeightReader.h"
#include "TerrainGridReading.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

constexpr uint16 WeightReaderMax = 255;

// component가 없는 칸 하나를 이웃에서 채운다.
class GridFill {
public:
    GridFill(const TerrainWorldEdit& edit, const TerrainGridReader& reader) noexcept
        : edit_(edit), reader_(reader), quads_(edit.ComponentSizeQuads()) {
    }

    // 이웃이 하나도 없으면 grid를 그대로 둔다.
    Result<void> Run(IntVec2 key, TerrainHeightGrid& grid) noexcept {
        const usize verts = static_cast<usize>(quads_) + 1;
        const IntVec2 low(key.x * quads_, key.y * quads_);
        const IntVec2 high(low.x + quads_, low.y + quads_);
        TerrainMissingHeights missing;
        const Side sides[] = {
            {IntVec2(-1, 0), {low, IntVec2(low.x, high.y)}, &missing.left},
            {IntVec2(1, 0), {IntVec2(high.x, low.y), high}, &missing.right},
            {IntVec2(0, -1), {low, IntVec2(high.x, low.y)}, &missing.top},
            {IntVec2(0, 1), {IntVec2(low.x, high.y), high}, &missing.bottom},
        };
        bool hasNeighbor = false;
        for (usize index = 0; index < SideCount; ++index) {
            const Side& side = sides[index];
            if (!edit_.HasComponent(key + side.offset)) {
                continue;
            }

            Array<uint16>& line = lines_[index];
            if (auto resized = line.TryResize(verts); !resized) {
                return resized;
            }

            if (auto read = reader_.Read(side.vertices, line.View()); !read) {
                return Result<void>::Failure(read.Error());
            }

            *side.target = line.View();
            hasNeighbor = true;
        }

        const IntVec2 offsets[] = {IntVec2(-1, -1), IntVec2(1, -1), IntVec2(-1, 1), IntVec2(1, 1)};
        for (usize index = 0; index < TerrainMissingHeights::CornerCount; ++index) {
            const IntVec2 offset = offsets[index];
            if (!edit_.HasComponent(key + offset)) {
                continue;
            }

            const IntVec2 vertex(offset.x < 0 ? low.x : high.x, offset.y < 0 ? low.y : high.y);
            uint16 value = 0;
            if (auto read = reader_.Read({vertex, vertex}, Span<uint16>(&value, 1)); !read) {
                return Result<void>::Failure(read.Error());
            }

            missing.corners[index] = value;
            hasNeighbor = true;
        }

        return hasNeighbor ? Copy(missing, low, grid) : Result<void>::Success();
    }

private:
    static constexpr usize SideCount = 4;

    struct Side {
        IntVec2 offset;
        TerrainVertexRect vertices;
        Span<const uint16>* target;
    };

    Result<void> Copy(const TerrainMissingHeights& missing, IntVec2 low,
                      TerrainHeightGrid& grid) noexcept {
        const int32 verts = quads_ + 1;
        if (auto resized = tile_.TryResize(static_cast<usize>(verts) * static_cast<usize>(verts));
            !resized) {
            return resized;
        }

        if (auto filled = missing.Fill(quads_, tile_.View()); !filled) {
            return filled;
        }

        const int32 minX = math::Max(low.x, grid.bounds.min.x);
        const int32 minY = math::Max(low.y, grid.bounds.min.y);
        const int32 maxX = math::Min(low.x + verts, grid.bounds.max.x);
        const int32 maxY = math::Min(low.y + verts, grid.bounds.max.y);
        for (int32 y = minY; y < maxY; ++y) {
            for (int32 x = minX; x < maxX; ++x) {
                const usize index = static_cast<usize>(y - low.y) * static_cast<usize>(verts) +
                                    static_cast<usize>(x - low.x);
                grid.At(x, y) = tile_[index];
            }
        }

        return Result<void>::Success();
    }

    const TerrainWorldEdit& edit_;
    const TerrainGridReader& reader_;
    int32 quads_ = 0;
    Array<uint16> lines_[SideCount] = {
        Array<uint16>(TerrainAllocator()), Array<uint16>(TerrainAllocator()),
        Array<uint16>(TerrainAllocator()), Array<uint16>(TerrainAllocator())};
    Array<uint16> tile_{TerrainAllocator()};
};

} // namespace

Result<TerrainEditAccess> TerrainEditHeightReader::Read(const TerrainVertexRect& rect,
                                                        Span<uint16> out) const noexcept {
    switch (kind_) {
    case TerrainHeightReadKind::Combined:
        return edit_.Data().ReadCombinedHeights(layerGuid_, rect, out);
    case TerrainHeightReadKind::Merged:
        return edit_.Data().ReadMergedHeights(rect, out);
    case TerrainHeightReadKind::Layer:
        break;
    }

    return edit_.Data().ReadHeights(layerGuid_, rect, out);
}

Result<TerrainEditAccess> TerrainEditWeightReader::Read(const TerrainVertexRect& rect,
                                                        Span<uint16> out) const noexcept {
    using ReadResult = Result<TerrainEditAccess>;
    Array<uint8> weights(TerrainAllocator());
    if (auto resized = weights.TryResize(out.Size()); !resized) {
        return ReadResult::Failure(resized.Error());
    }

    // component가 없는 정점은 읽기가 바꾸지 않으므로 지금 값을 넣어 둔다.
    for (usize index = 0; index < out.Size(); ++index) {
        weights[index] = static_cast<uint8>(math::Min(out[index], WeightReaderMax));
    }

    auto read = edit_.Data().ReadWeights(layerGuid_, layerInfo_, rect, weights.View());
    if (!read) {
        return read;
    }

    for (usize index = 0; index < out.Size(); ++index) {
        out[index] = weights[index];
    }

    return read;
}

Result<bool> ReadTerrainGrid(const TerrainWorldEdit& edit, const TerrainGridReader& reader,
                             const IntRect& rect, TerrainHeightGrid& grid) noexcept {
    using ReadResult = Result<bool>;
    if (auto reset = grid.Reset(rect); !reset) {
        return ReadResult::Failure(reset.Error());
    }

    for (uint16& value : grid.heights) {
        value = reader.Background();
    }

    const TerrainVertexRect vertices{rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
    auto read = reader.Read(vertices, grid.heights.View());
    if (!read || read.Value().skippedVertices == 0) {
        return read ? ReadResult::Success(false) : ReadResult::Failure(read.Error());
    }

    // 빈 칸을 먼저 채우고, 이웃과 겹치는 줄이 이웃의 값이 되게 한 번 더 읽는다.
    const int32 quads = edit.ComponentSizeQuads();
    const IntVec2 first = TerrainWorldEdit::FirstKey(vertices, quads);
    const IntVec2 last = TerrainWorldEdit::LastKey(vertices, quads);
    GridFill fill(edit, reader);
    for (int32 y = first.y; y <= last.y; ++y) {
        for (int32 x = first.x; x <= last.x; ++x) {
            if (edit.HasComponent(IntVec2(x, y))) {
                continue;
            }

            if (auto filled = fill.Run(IntVec2(x, y), grid); !filled) {
                return ReadResult::Failure(filled.Error());
            }
        }
    }

    read = reader.Read(vertices, grid.heights.View());
    return read ? ReadResult::Success(true) : ReadResult::Failure(read.Error());
}

Result<bool> ReadTerrainGridCorners(const TerrainGridReader& reader, const IntRect& extent,
                                    const Vec2d& position, TerrainHeightGrid& corners) noexcept {
    using ReadResult = Result<bool>;
    // 지형 밖의 자리에는 읽을 값이 없다. 정수로 바꾸기 전에 거른다.
    const bool isOnTerrain = position.x >= static_cast<double>(extent.min.x) &&
                             position.y >= static_cast<double>(extent.min.y) &&
                             position.x <= static_cast<double>(extent.max.x - 1) &&
                             position.y <= static_cast<double>(extent.max.y - 1);
    if (!isOnTerrain) {
        return ReadResult::Success(false);
    }

    // 자리를 둘러싼 칸을 읽는다. 자리가 빈 칸과의 경계 위면 component가 있는 쪽 칸을 쓴다.
    const IntVec2 cell(math::FloorToInt32(position.x), math::FloorToInt32(position.y));
    const IntVec2 cells[] = {cell, IntVec2(cell.x - 1, cell.y), IntVec2(cell.x, cell.y - 1),
                             IntVec2(cell.x - 1, cell.y - 1)};
    for (const IntVec2& low : cells) {
        const bool holdsPosition = position.x <= static_cast<double>(low.x) + 1.0 &&
                                   position.y <= static_cast<double>(low.y) + 1.0;
        if (!holdsPosition) {
            continue;
        }

        if (auto reset = corners.Reset(IntRect(low, IntVec2(low.x + 2, low.y + 2))); !reset) {
            return ReadResult::Failure(reset.Error());
        }

        auto read = reader.Read({low, IntVec2(low.x + 1, low.y + 1)}, corners.heights.View());
        if (!read) {
            return ReadResult::Failure(read.Error());
        }

        if (read.Value().skippedVertices == 0) {
            return ReadResult::Success(true);
        }
    }

    return ReadResult::Success(false);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
