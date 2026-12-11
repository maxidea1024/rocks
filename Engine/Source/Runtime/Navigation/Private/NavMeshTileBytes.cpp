// navmesh tile 데이터 byte 꺼내기(Docs/Design/Navigation 4.7절·4.10절 NV4a2).
#include <Navigation/NavMeshTileBytes.h>

#include "NavMeshState.h"
#include "NavTileCanonical.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

#include <DetourCommon.h>

namespace rocks::navigation {

namespace {

constexpr usize TileSizeBytes = 4;

// tile slot과 좌표다(좌표 순 정렬용).
struct TileSlot {
    int y = 0;
    int x = 0;
    int layer = 0;
    int slot = 0;
};

bool SlotBefore(const TileSlot& a, const TileSlot& b) noexcept {
    if (a.y != b.y) {
        return a.y < b.y;
    }

    if (a.x != b.x) {
        return a.x < b.x;
    }

    return a.layer < b.layer;
}

bool Append(Array<uint8>& out, const void* bytes, usize size) noexcept {
    return out.TryAppend(Span<const uint8>(static_cast<const uint8*>(bytes), size)).IsOk();
}

// tile 하나를 쓴다: link 영역을 빼고 다각형 firstLink를 0으로, off-mesh 정점을 연결 끝점으로 둔
// 데이터다(link는 addTile이 이웃 순서·salt로 채우고 off-mesh 정점은 붙은 이웃에 맞춰 고쳐진다 —
// 6.2절 ND28, Detour 데이터 배치는 dtNavMesh::addTile과 같다). 실패: CorruptData(배치가 tile 데이터
// 크기를 넘음, 연결 색인이 범위 밖), OutOfMemory.
Result<void> AppendTile(const dtMeshTile& tile, Array<float>& verts, Array<uint8>& out) noexcept {
    const dtMeshHeader& header = *tile.header;
    const usize headerSize = static_cast<usize>(dtAlign4(sizeof(dtMeshHeader)));
    const usize vertsSize = static_cast<usize>(dtAlign4(sizeof(float) * 3 * header.vertCount));
    const usize polysSize = static_cast<usize>(dtAlign4(sizeof(dtPoly) * header.polyCount));
    const usize linksSize = static_cast<usize>(dtAlign4(sizeof(dtLink) * header.maxLinkCount));
    const usize dataSize = static_cast<usize>(tile.dataSize);
    const usize restStart = headerSize + vertsSize + polysSize + linksSize;
    if (restStart > dataSize) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 size = static_cast<uint32>(dataSize - linksSize);
    uint8 prefix[TileSizeBytes];
    for (usize i = 0; i < TileSizeBytes; ++i) {
        prefix[i] = static_cast<uint8>(size >> (8 * i));
    }

    if (const ErrorCode canonical = CanonicalTileVerts(tile, verts); canonical != ErrorCode::None) {
        return Result<void>::Failure(canonical);
    }

    const usize vertBytes = verts.Size() * sizeof(float);
    if (!Append(out, prefix, TileSizeBytes) || !Append(out, tile.data, headerSize) ||
        !Append(out, verts.Data(), vertBytes) ||
        !Append(out, tile.data + headerSize + vertBytes, vertsSize - vertBytes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint8* polys = tile.data + headerSize + vertsSize;
    for (int i = 0; i < header.polyCount; ++i) {
        dtPoly poly;
        memcpy(&poly, polys + static_cast<usize>(i) * sizeof(dtPoly), sizeof(dtPoly));
        poly.firstLink = 0;
        if (!Append(out, &poly, sizeof(dtPoly))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const usize polyBytes = sizeof(dtPoly) * static_cast<usize>(header.polyCount);
    if (!Append(out, polys + polyBytes, polysSize - polyBytes) ||
        !Append(out, tile.data + restStart, dataSize - restStart)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendTileBytes(const NavMesh& navMesh, Array<uint8>& out) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const dtNavMesh& mesh = *state->mesh;
    Array<TileSlot> slots(NavigationAllocator());
    for (int slot = 0; slot < mesh.getMaxTiles(); ++slot) {
        const dtMeshTile* tile = mesh.getTile(slot);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        if (!slots.TryPushBack(
                TileSlot{tile->header->y, tile->header->x, tile->header->layer, slot})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(slots.View(), &SlotBefore);
    const usize before = out.Size();
    Array<float> verts(NavigationAllocator());
    for (const TileSlot& entry : slots) {
        if (Result<void> appended = AppendTile(*mesh.getTile(entry.slot), verts, out); !appended) {
            (void)out.TryResize(before);
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::navigation
