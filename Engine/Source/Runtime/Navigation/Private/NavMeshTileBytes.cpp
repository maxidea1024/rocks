// navmesh tile 데이터 byte 꺼내기(Docs/Design/Navigation 4.7절).
#include <Navigation/NavMeshTileBytes.h>

#include "NavMeshState.h"

#include <Core/Containers/Span.h>

namespace rocks::navigation {

namespace {

constexpr usize TileSizeBytes = 4;

} // namespace

Result<void> AppendTileBytes(const NavMesh& navMesh, Array<uint8>& out) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize before = out.Size();
    const dtNavMesh& mesh = *state->mesh;
    for (int slot = 0; slot < mesh.getMaxTiles(); ++slot) {
        const dtMeshTile* tile = mesh.getTile(slot);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        const uint32 size = static_cast<uint32>(tile->dataSize);
        uint8 prefix[TileSizeBytes];
        for (usize i = 0; i < TileSizeBytes; ++i) {
            prefix[i] = static_cast<uint8>(size >> (8 * i));
        }

        if (!out.TryAppend(Span<const uint8>(prefix, TileSizeBytes)) ||
            !out.TryAppend(Span<const uint8>(tile->data, static_cast<usize>(tile->dataSize)))) {
            (void)out.TryResize(before);
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::navigation
