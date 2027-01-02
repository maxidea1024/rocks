// 레벨 navigation 데이터를 셀에 나누는 계산이다(Docs/Design/Navigation 8.3절 NV9a).
#include <Navigation/NavLevelDataSplit.h>

#include "NavLevelDataFormat.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <string.h>

#include <DetourNavMesh.h>

namespace rocks {

namespace {

// 셀 고르기 상자의 여유(cm)다. XY는 안으로 줄여 이웃 셀에 걸치지 않게 하고 Z는 밖으로 넓힌다(UE
// WorldPartitionNavigationDataBuilder와 같은 값).
constexpr double ChunkPlacementMargin = 1.0;
// double이 정확히 담는 정수 범위(2^53)다.
constexpr double MaxExactChunkIndex = 9007199254740992.0;

// tile 하나와 그 묶음 칸이다.
struct ChunkedTile {
    double cellX = 0.0;
    double cellY = 0.0;
    NavChunkTile tile;
};

bool ChunkTileBefore(const NavChunkTile& a, const NavChunkTile& b) noexcept {
    return a.agent != b.agent ? a.agent < b.agent : a.tile < b.tile;
}

bool ChunkedTileBefore(const ChunkedTile& a, const ChunkedTile& b) noexcept {
    if (a.cellY != b.cellY) {
        return a.cellY < b.cellY;
    }

    if (a.cellX != b.cellX) {
        return a.cellX < b.cellX;
    }

    return ChunkTileBefore(a.tile, b.tile);
}

// tile이 덮는 World 상자다. Recast 축은 (−X, Z, −Y)이고 원점 기준이다.
Box<double> TileWorldBox(const NavLevelAgent& agent, const NavLevelTile& tile) noexcept {
    // 표면만 있는 좌표는 다시 지을 수 있는 높이 전체를 덮는다.
    float minHeight = agent.minHeight;
    float maxHeight = agent.maxHeight;
    if (!tile.bytes.IsEmpty()) {
        // 연 데이터는 tile 크기와 magic을 이미 검사했다.
        dtMeshHeader header;
        memcpy(&header, tile.bytes.Data(), sizeof(header));
        minHeight = header.bmin[1];
        maxHeight = header.bmax[1];
    }

    const double width = static_cast<double>(agent.tileWidth);
    const double maxX = agent.origin.x - static_cast<double>(tile.coord.x) * width;
    const double maxY = agent.origin.y - static_cast<double>(tile.coord.y) * width;
    return Box<double>(
        Vec3d(maxX - width, maxY - width, agent.origin.z + static_cast<double>(minHeight)),
        Vec3d(maxX, maxY, agent.origin.z + static_cast<double>(maxHeight)));
}

// 중심이 든 묶음 칸 번호다.
double ChunkIndexOf(double origin, int32 tileIndex, double tileWidth, double chunkSize) noexcept {
    return math::Floor((origin - (static_cast<double>(tileIndex) + 0.5) * tileWidth) / chunkSize);
}

bool ExactChunkIndex(double index) noexcept {
    return math::IsFinite(index) && math::Abs(index) < MaxExactChunkIndex;
}

navigation::NavLevelAgentHead HeadOf(const NavLevelAgent& agent) noexcept {
    navigation::NavLevelAgentHead head;
    head.name = agent.name;
    head.fingerprint = agent.fingerprint;
    head.origin = agent.origin;
    head.tileWidth = agent.tileWidth;
    head.minHeight = agent.minHeight;
    head.maxHeight = agent.maxHeight;
    head.hasSurfaces = agent.hasSurfaces;
    return head;
}

Result<Array<uint8>> FailedBytes(ErrorCode error) noexcept {
    return Result<Array<uint8>>::Failure(error);
}

Result<Array<uint8>> CheckedBytes(Array<uint8>& bytes) noexcept {
    if (bytes.Size() > NavMaxLevelDataBytes) {
        return FailedBytes(ErrorCode::CapacityExceeded);
    }

    return Result<Array<uint8>>::Success(Move(bytes));
}

// 칸 하나의 tile 구간으로 묶음을 만든다. 구간은 비지 않는다.
Result<void> AppendChunk(const NavLevelData& whole, double chunkSize, Span<const ChunkedTile> tiles,
                         Array<NavTileChunk>& out) noexcept {
    NavTileChunk chunk;
    if (Result<void> reserved = chunk.tiles.TryReserve(tiles.Size()); !reserved) {
        return reserved;
    }

    for (usize i = 0; i < tiles.Size(); ++i) {
        const NavChunkTile& at = tiles[i].tile;
        const NavLevelAgent& agent = whole.Agents()[at.agent];
        const Box<double> box = TileWorldBox(agent, agent.tiles[at.tile]);
        chunk.content = i == 0 ? box : chunk.content.Union(box);
        (void)chunk.tiles.TryPushBack(at);
    }

    const double minX = tiles[0].cellX * chunkSize;
    const double minY = tiles[0].cellY * chunkSize;
    chunk.placement = Box<double>(Vec3d(minX + ChunkPlacementMargin, minY + ChunkPlacementMargin,
                                        chunk.content.min.z - ChunkPlacementMargin),
                                  Vec3d(minX + chunkSize - ChunkPlacementMargin,
                                        minY + chunkSize - ChunkPlacementMargin,
                                        chunk.content.max.z + ChunkPlacementMargin));
    return out.TryPushBack(Move(chunk));
}

} // namespace

Result<void> BuildNavTileChunks(const NavLevelData& whole, double chunkSize,
                                Array<NavTileChunk>& out) noexcept {
    out.Clear();
    if (whole.Kind() != NavLevelDataKind::Whole || !math::IsFinite(chunkSize) ||
        chunkSize < NavMinTileChunkSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize tileCount = 0;
    for (const NavLevelAgent& agent : whole.Agents()) {
        tileCount += agent.tiles.Size();
    }

    Array<ChunkedTile> tiles(NavigationAllocator());
    if (Result<void> reserved = tiles.TryReserve(tileCount); !reserved) {
        return reserved;
    }

    for (usize k = 0; k < whole.Agents().Size(); ++k) {
        const NavLevelAgent& agent = whole.Agents()[k];
        const double width = static_cast<double>(agent.tileWidth);
        for (usize i = 0; i < agent.tiles.Size(); ++i) {
            const NavTileCoord coord = agent.tiles[i].coord;
            ChunkedTile entry;
            entry.cellX = ChunkIndexOf(agent.origin.x, coord.x, width, chunkSize);
            entry.cellY = ChunkIndexOf(agent.origin.y, coord.y, width, chunkSize);
            entry.tile = NavChunkTile{static_cast<uint32>(k), static_cast<uint32>(i)};
            if (!ExactChunkIndex(entry.cellX) || !ExactChunkIndex(entry.cellY)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            (void)tiles.TryPushBack(entry);
        }
    }

    algo::Sort(tiles.View(), &ChunkedTileBefore);
    usize first = 0;
    while (first < tiles.Size()) {
        usize end = first + 1;
        while (end < tiles.Size() && tiles[end].cellX == tiles[first].cellX &&
               tiles[end].cellY == tiles[first].cellY) {
            ++end;
        }

        const Span<const ChunkedTile> group(tiles.Data() + first, end - first);
        if (Result<void> added = AppendChunk(whole, chunkSize, group, out); !added) {
            out.Clear();
            return added;
        }

        first = end;
    }

    return Result<void>::Success();
}

Result<Array<uint8>> WriteNavMainData(const NavLevelData& whole) noexcept {
    if (whole.Kind() != NavLevelDataKind::Whole || whole.Agents().IsEmpty()) {
        return FailedBytes(ErrorCode::InvalidArgument);
    }

    Array<uint8> bytes(NavigationAllocator());
    Array<NavTileCoord> coords(NavigationAllocator());
    navigation::NavByteWriter writer(bytes);
    if (!navigation::WriteLevelDataHeader(writer, NavLevelDataKind::Main,
                                          static_cast<uint32>(whole.Agents().Size()))) {
        return FailedBytes(ErrorCode::OutOfMemory);
    }

    for (const NavLevelAgent& agent : whole.Agents()) {
        coords.Clear();
        if (!coords.TryReserve(agent.tiles.Size())) {
            return FailedBytes(ErrorCode::OutOfMemory);
        }

        for (const NavLevelTile& tile : agent.tiles) {
            (void)coords.TryPushBack(tile.coord);
        }

        navigation::NavLevelAgentHead head = HeadOf(agent);
        head.boxes = agent.boxes.View();
        head.streamed = coords.View();
        if (!navigation::WriteLevelDataAgent(writer, head, 0)) {
            return FailedBytes(ErrorCode::OutOfMemory);
        }
    }

    return CheckedBytes(bytes);
}

Result<Array<uint8>> WriteNavCellData(const NavLevelData& whole,
                                      Span<const NavTileChunk* const> chunks) noexcept {
    if (whole.Kind() != NavLevelDataKind::Whole || chunks.IsEmpty()) {
        return FailedBytes(ErrorCode::InvalidArgument);
    }

    Array<NavChunkTile> tiles(NavigationAllocator());
    for (const NavTileChunk* chunk : chunks) {
        if (chunk == nullptr) {
            return FailedBytes(ErrorCode::InvalidArgument);
        }

        if (!tiles.TryAppend(chunk->tiles.View())) {
            return FailedBytes(ErrorCode::OutOfMemory);
        }
    }

    // 원본 tile은 (y, x) 순이므로 번호 순이 곧 쓰는 순서다.
    algo::Sort(tiles.View(), &ChunkTileBefore);
    uint32 agentCount = 0;
    for (usize i = 0; i < tiles.Size(); ++i) {
        const NavChunkTile& at = tiles[i];
        if (at.agent >= whole.Agents().Size() || at.tile >= whole.Agents()[at.agent].tiles.Size() ||
            (i > 0 && !ChunkTileBefore(tiles[i - 1], at))) {
            return FailedBytes(ErrorCode::InvalidArgument);
        }

        agentCount += i == 0 || tiles[i - 1].agent != at.agent ? 1u : 0u;
    }

    if (agentCount == 0) {
        return FailedBytes(ErrorCode::InvalidArgument);
    }

    Array<uint8> bytes(NavigationAllocator());
    navigation::NavByteWriter writer(bytes);
    if (!navigation::WriteLevelDataHeader(writer, NavLevelDataKind::Cell, agentCount)) {
        return FailedBytes(ErrorCode::OutOfMemory);
    }

    usize first = 0;
    while (first < tiles.Size()) {
        usize end = first + 1;
        while (end < tiles.Size() && tiles[end].agent == tiles[first].agent) {
            ++end;
        }

        const NavLevelAgent& agent = whole.Agents()[tiles[first].agent];
        if (!navigation::WriteLevelDataAgent(writer, HeadOf(agent),
                                             static_cast<uint32>(end - first))) {
            return FailedBytes(ErrorCode::OutOfMemory);
        }

        for (usize i = first; i < end; ++i) {
            const NavLevelTile& tile = agent.tiles[tiles[i].tile];
            if (!navigation::WriteLevelDataTile(writer, tile.coord,
                                                static_cast<uint32>(tile.bytes.Size())) ||
                !writer.Bytes(tile.bytes.Data(), tile.bytes.Size()) ||
                !navigation::WriteLevelDataSurface(writer, tile.surface)) {
                return FailedBytes(ErrorCode::OutOfMemory);
            }
        }

        first = end;
    }

    return CheckedBytes(bytes);
}

} // namespace rocks
