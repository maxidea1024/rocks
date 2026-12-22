#include <Renderer/TerrainSharedGeometry.h>

#include <RenderData/RenderMeshDesc.h>

namespace rocks::render {

namespace {

constexpr uint32 TerrainGeometryVertexBytes = 4;
constexpr uint32 TerrainGeometryIndicesPerQuad = 6;

void TerrainWriteIndex(uint8* out, uint32 value, bool use32Bit) noexcept {
    out[0] = static_cast<uint8>(value);
    out[1] = static_cast<uint8>(value >> 8);
    if (use32Bit) {
        out[2] = static_cast<uint8>(value >> 16);
        out[3] = static_cast<uint8>(value >> 24);
    }
}

} // namespace

int32 TerrainMaxLodIndex(uint32 subsectionSizeQuads) noexcept {
    int32 lod = 0;
    while ((uint64{1} << (lod + 1)) < uint64{subsectionSizeQuads} + 1) {
        ++lod;
    }

    return lod;
}

Result<void> BuildTerrainSharedGeometry(uint32 subsectionSizeQuads, uint32 numSubsections,
                                        TerrainSharedGeometry& out) noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    out.vertexCount = 0;
    out.use32BitIndices = false;
    out.lodCount = 0;
    for (TerrainLodIndexRange& range : out.lods) {
        range = {};
    }

    const uint32 verts = subsectionSizeQuads + 1;
    if (subsectionSizeQuads < TerrainMinSubsectionSizeQuads ||
        subsectionSizeQuads > TerrainMaxSubsectionSizeQuads || (verts & subsectionSizeQuads) != 0 ||
        numSubsections == 0 || numSubsections > TerrainMaxSubsections) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 vertexCount = verts * verts * numSubsections * numSubsections;
    const bool use32Bit = TerrainUses32BitIndices(vertexCount);
    const uint32 indexBytes = use32Bit ? 4u : 2u;
    const uint32 lodCount = static_cast<uint32>(TerrainMaxLodIndex(subsectionSizeQuads)) + 1;
    uint64 indexTotal = 0;
    for (uint32 lod = 0; lod < lodCount; ++lod) {
        const uint64 lodQuads = (verts >> lod) - 1;
        indexTotal += uint64{numSubsections} * numSubsections * lodQuads * lodQuads *
                      TerrainGeometryIndicesPerQuad;
    }

    if (auto resized = out.vertices.TryResize(usize{vertexCount} * TerrainGeometryVertexBytes);
        !resized) {
        return resized;
    }

    if (auto resized = out.indices.TryResize(static_cast<usize>(indexTotal) * indexBytes);
        !resized) {
        out.vertices.Clear();
        return resized;
    }

    // 정점: subY → subX → y → x(UE FLandscapeVertexBuffer::InitRHI).
    usize at = 0;
    for (uint32 subY = 0; subY < numSubsections; ++subY) {
        for (uint32 subX = 0; subX < numSubsections; ++subX) {
            for (uint32 y = 0; y < verts; ++y) {
                for (uint32 x = 0; x < verts; ++x) {
                    out.vertices[at++] = static_cast<uint8>(x);
                    out.vertices[at++] = static_cast<uint8>(y);
                    out.vertices[at++] = static_cast<uint8>(subX);
                    out.vertices[at++] = static_cast<uint8>(subY);
                }
            }
        }
    }

    // LOD마다 subsection 사각형을 이어 쓴다(UE FLandscapeSharedBuffers::CreateIndexBuffers).
    uint32 written = 0;
    for (uint32 lod = 0; lod < lodCount; ++lod) {
        const uint32 lodQuads = (verts >> lod) - 1;
        out.lods[lod].first = written;
        uint32 subOffset = 0;
        for (uint32 subY = 0; subY < numSubsections; ++subY) {
            for (uint32 subX = 0; subX < numSubsections; ++subX) {
                for (uint32 y = 0; y < lodQuads; ++y) {
                    for (uint32 x = 0; x < lodQuads; ++x) {
                        const uint32 i00 = x + y * verts + subOffset;
                        const uint32 i10 = (x + 1) + y * verts + subOffset;
                        const uint32 i11 = (x + 1) + (y + 1) * verts + subOffset;
                        const uint32 i01 = x + (y + 1) * verts + subOffset;
                        const uint32 triangles[TerrainGeometryIndicesPerQuad] = {i00, i11, i10,
                                                                                 i00, i01, i11};
                        for (const uint32 index : triangles) {
                            TerrainWriteIndex(out.indices.Data() + usize{written} * indexBytes,
                                              index, use32Bit);
                            ++written;
                        }
                    }
                }

                subOffset += verts * verts;
            }
        }

        out.lods[lod].count = written - out.lods[lod].first;
    }

    out.vertexCount = vertexCount;
    out.use32BitIndices = use32Bit;
    out.lodCount = lodCount;
    return Result<void>::Success();
}

void BuildTerrainVertexLayout(MaterialVertexLayout& out) noexcept {
    out = MaterialVertexLayout{};
    out.attributes[0] =
        graphics::VertexAttribute{RenderMeshPositionLocation, graphics::VertexFormat::UByte4, 0, 0};
    out.attributeCount = 1;
    out.streams[0] = graphics::VertexStream{TerrainVertexStride, graphics::VertexStepRate::Vertex};
    out.sources[0] = 0;
    out.streamCount = 1;
}

} // namespace rocks::render
