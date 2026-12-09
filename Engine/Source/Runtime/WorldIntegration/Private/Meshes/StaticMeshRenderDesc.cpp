#include <WorldIntegration/Meshes/StaticMeshRenderDesc.h>

#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>

namespace rocks {

namespace {

// 21.5절 location 표다.
constexpr uint32 PositionLocation = 0;
constexpr uint32 TangentLocation = 1;
constexpr uint32 NormalLocation = 2;
constexpr uint32 FirstTexCoordLocation = 3;
constexpr uint32 ColorLocation = 7;

Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// stream이 덩어리 안이고 정점마다 stride byte인가다.
bool StreamFits(const MeshRenderStream& stream, uint64 dataBytes, uint64 stride,
                uint32 vertexCount) noexcept {
    return stream.offset <= dataBytes && stream.byteSize <= dataBytes - stream.offset &&
           stream.byteSize == stride * vertexCount;
}

template <class Lod>
Result<void> MakeStreams(const Lod& lod, render::RenderBufferRef bulk, const MeshBounds& bounds,
                         StaticMeshRenderStreams& out) noexcept {
    const uint64 dataBytes = lod.data.rawBytes;
    const uint32 vertexCount = lod.vertexCount;
    out.sections.Clear();
    out.sectionMaterialIndices.Clear();
    out.desc = render::RenderMeshDesc{};
    if (vertexCount == 0 || lod.sections.IsEmpty() ||
        lod.texCoords.Size() > StaticMeshRenderTexCoordPairs) {
        return Invalid();
    }

    uint32 count = 0;
    // 위치(Float3 필수)다.
    if (lod.positions.vertexFormat != static_cast<uint32>(graphics::VertexFormat::Float3) ||
        !StreamFits(lod.positions, dataBytes, VertexFormatSize(graphics::VertexFormat::Float3),
                    vertexCount)) {
        return Invalid();
    }

    out.streams[count++] = {bulk, lod.positions.offset,
                            VertexFormatSize(graphics::VertexFormat::Float3),
                            graphics::VertexFormat::Float3, PositionLocation};

    // tangent 기저(원소 둘 — tangent, 법선)다.
    auto basisFormat = graphics::VertexFormatFromNumber(lod.tangentBasis.vertexFormat);
    if (!basisFormat || (basisFormat.Value() != graphics::VertexFormat::Byte4Snorm &&
                         basisFormat.Value() != graphics::VertexFormat::Short4Snorm)) {
        return Invalid();
    }

    const uint32 basisElement = VertexFormatSize(basisFormat.Value());
    if (!StreamFits(lod.tangentBasis, dataBytes, uint64{basisElement} * 2, vertexCount)) {
        return Invalid();
    }

    out.streams[count++] = {bulk, lod.tangentBasis.offset, basisElement * 2, basisFormat.Value(),
                            TangentLocation};
    out.streams[count++] = {bulk, lod.tangentBasis.offset + basisElement, basisElement * 2,
                            basisFormat.Value(), NormalLocation};

    // UV 쌍이다(마지막 원소만 한 채널일 수 있다).
    uint32 channels = 0;
    for (usize pair = 0; pair < lod.texCoords.Size(); ++pair) {
        const MeshRenderStream& stream = lod.texCoords[pair];
        auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
        if (!format) {
            return Invalid();
        }

        const graphics::VertexFormat value = format.Value();
        const bool two =
            value == graphics::VertexFormat::Half4 || value == graphics::VertexFormat::Float4;
        const bool one =
            value == graphics::VertexFormat::Half2 || value == graphics::VertexFormat::Float2;
        const bool last = pair + 1 == lod.texCoords.Size();
        if (!(two || (one && last)) ||
            !StreamFits(stream, dataBytes, VertexFormatSize(value), vertexCount)) {
            return Invalid();
        }

        out.streams[count++] = {bulk, stream.offset, VertexFormatSize(value), value,
                                FirstTexCoordLocation + static_cast<uint32>(pair)};
        channels += two ? 2u : 1u;
    }

    // 색(없을 수 있다)이다.
    if (lod.colors.vertexFormat != MeshRenderStreamNone) {
        auto format = graphics::VertexFormatFromNumber(lod.colors.vertexFormat);
        if (!format ||
            (format.Value() != graphics::VertexFormat::Bgra8Unorm &&
             format.Value() != graphics::VertexFormat::UByte4Unorm) ||
            !StreamFits(lod.colors, dataBytes, VertexFormatSize(format.Value()), vertexCount)) {
            return Invalid();
        }

        out.streams[count++] = {bulk, lod.colors.offset, VertexFormatSize(format.Value()),
                                format.Value(), ColorLocation};
    }

    // index와 section이다.
    auto indexFormat = graphics::IndexFormatFromNumber(lod.indexFormat);
    if (!indexFormat) {
        return Invalid();
    }

    const uint64 indexBytes = graphics::IndexFormatSize(indexFormat.Value());
    const MeshRenderStream& indices = lod.indices;
    if (indices.offset > dataBytes || indices.byteSize > dataBytes - indices.offset ||
        indices.byteSize % (indexBytes * 3) != 0) {
        return Invalid();
    }

    const uint64 indexCount = indices.byteSize / indexBytes;
    if (auto reserved = out.sections.TryEnsureCapacity(lod.sections.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.sectionMaterialIndices.TryEnsureCapacity(lod.sections.Size());
        !reserved) {
        return reserved;
    }

    for (const MeshRenderSection& section : lod.sections) {
        const uint64 first = section.firstIndex;
        const uint64 sectionIndices = uint64{section.triangleCount} * 3;
        if (first > indexCount || sectionIndices > indexCount - first) {
            out.sections.Clear();
            out.sectionMaterialIndices.Clear();
            return Invalid();
        }

        (void)out.sections.TryPushBack(
            render::RenderMeshSection{section.firstIndex, static_cast<uint32>(sectionIndices)});
        (void)out.sectionMaterialIndices.TryPushBack(section.materialIndex);
    }

    render::RenderMeshDesc& desc = out.desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(out.streams, count);
    desc.indices = {bulk, indices.offset, indexFormat.Value()};
    desc.sections = out.sections.View();
    desc.bounds.center = bounds.box.Center();
    desc.bounds.extent = bounds.box.HalfExtents();
    desc.bounds.sphereRadius = bounds.sphereRadius;
    desc.texCoordCount = channels;
    desc.vertexCount = vertexCount;
    return Result<void>::Success();
}

} // namespace

Result<void> MakeStaticMeshRenderDesc(const StaticMeshRenderLod& lod, render::RenderBufferRef bulk,
                                      const MeshBounds& bounds,
                                      StaticMeshRenderStreams& out) noexcept {
    return MakeStreams(lod, bulk, bounds, out);
}

Result<void> MakeSkinnedMeshRenderDesc(const SkinnedRenderLod& lod, render::RenderBufferRef bulk,
                                       const MeshBounds& bounds,
                                       StaticMeshRenderStreams& out) noexcept {
    return MakeStreams(lod, bulk, bounds, out);
}

} // namespace rocks
