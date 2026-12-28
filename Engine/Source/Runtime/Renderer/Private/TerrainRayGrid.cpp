#include <Renderer/TerrainRayGrid.h>

#include <Renderer/TerrainSharedGeometry.h>

namespace rocks::render {

Result<void> BuildTerrainRayGrid(uint32 sideVertices, uint32 subsections,
                                 Array<uint8>& out) noexcept {
    out.Clear();
    if (sideVertices < 2 || subsections == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 indexBytes =
        TerrainUses32BitIndices(TerrainRayGridVertices(sideVertices, subsections)) ? 4u : 2u;
    const usize bytes = usize{TerrainRayGridTriangles(sideVertices, subsections)} * 3 * indexBytes;
    if (auto sized = out.TryResize(bytes); !sized) {
        return sized;
    }

    usize at = 0;
    for (uint32 subsection = 0; subsection < subsections * subsections; ++subsection) {
        const uint32 first = subsection * sideVertices * sideVertices;
        for (uint32 y = 0; y + 1 < sideVertices; ++y) {
            for (uint32 x = 0; x + 1 < sideVertices; ++x) {
                const uint32 i00 = first + y * sideVertices + x;
                const uint32 i10 = i00 + 1;
                const uint32 i01 = i00 + sideVertices;
                const uint32 i11 = i01 + 1;
                const uint32 triangles[] = {i00, i11, i10, i00, i01, i11};
                for (const uint32 index : triangles) {
                    for (uint32 byte = 0; byte < indexBytes; ++byte) {
                        out[at++] = static_cast<uint8>(index >> (byte * 8));
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
