#pragma once

#include <Core/Error.h>
#include <Core/Containers/Array.h>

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

} // namespace rocks::navigation
