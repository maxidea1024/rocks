#pragma once

#include <Core/Error.h>
#include <Core/Containers/Array.h>
#include <Navigation/NavAreaTable.h>
#include <string.h>

#include <DetourNavMesh.h>

namespace rocks::navigation {

// tile 정점을 정규형으로 out에 복사한다(Docs/Design/Navigation 6.2절 ND28): Detour는 tile을 붙일 때
// off-mesh 다각형 정점을 붙은 다각형 위 점으로 고쳐 쓰므로, 그 두 정점을 연결 원래 끝점
// (dtOffMeshConnection::pos — dtCreateNavMeshData가 쓴 값)으로 되돌린다. 그러면 내보낸 byte가 붙은
// 이웃과 관계없다. out은 vertCount × 3 float다. 실패: CorruptData(연결 다각형·정점 색인이 범위 밖),
// OutOfMemory.
inline ErrorCode CanonicalTileVerts(const dtMeshTile& tile, Array<float>& out) noexcept {
    const dtMeshHeader& header = *tile.header;
    const usize floats = static_cast<usize>(header.vertCount) * 3;
    out.Clear();
    if (!out.TryAppend(Span<const float>(tile.verts, floats))) {
        return ErrorCode::OutOfMemory;
    }

    for (int i = 0; i < header.offMeshConCount; ++i) {
        const dtOffMeshConnection& con = tile.offMeshCons[i];
        if (con.poly >= header.polyCount) {
            return ErrorCode::CorruptData;
        }

        const dtPoly& poly = tile.polys[con.poly];
        for (int end = 0; end < 2; ++end) {
            const usize vertex = poly.verts[end];
            if (vertex >= static_cast<usize>(header.vertCount)) {
                return ErrorCode::CorruptData;
            }

            for (usize axis = 0; axis < 3; ++axis) {
                out[vertex * 3 + axis] = con.pos[end * 3 + static_cast<int>(axis)];
            }
        }
    }

    return ErrorCode::None;
}

// tile 다각형 index의 정규형을 poly에 쓴다: firstLink 0(link는 addTile이 채운다 — ND28), smart
// link(userId != 0) off-mesh 다각형은 area Null·flags 0(6.11절 ND49 — 칠한 상태는 실행 중 값이고
// 붙일 때 다시 칠한다). index는 다각형 범위 안이어야 한다.
inline void CanonicalTilePoly(const dtMeshTile& tile, int index, dtPoly& poly) noexcept {
    memcpy(&poly, tile.polys + index, sizeof(dtPoly));
    poly.firstLink = 0;
    if (poly.getType() != DT_POLYTYPE_OFFMESH_CONNECTION) {
        return;
    }

    const dtMeshHeader& header = *tile.header;
    for (int i = 0; i < header.offMeshConCount; ++i) {
        const dtOffMeshConnection& con = tile.offMeshCons[i];
        if (static_cast<int>(con.poly) == index && con.userId != 0) {
            poly.setArea(NavAreaNull);
            poly.flags = 0;
            return;
        }
    }
}

} // namespace rocks::navigation
