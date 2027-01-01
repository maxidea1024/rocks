#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/Common/MeshBounds.h>
#include <Mesh/Common/MeshRenderSection.h>
#include <Mesh/Common/MeshRenderStream.h>
#include <RenderData/RenderMeshDesc.h>

// 정적·skinned 쿠킹 LOD → 렌더 메시 기술의 공통 부분이다(Docs/Design/Renderer 22.5절·23.7절
// RS0b4a, 38.5d절 RS12d1). 두 LOD 타입은 위치·기저·UV·색·index·section 필드 이름이 같다.
namespace rocks::mesh_render_desc {

inline Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// stream이 덩어리 안이고 정점마다 stride byte인가다.
inline bool StreamFits(const MeshRenderStream& stream, uint64 dataBytes, uint64 stride,
                       uint32 vertexCount) noexcept {
    return stream.offset <= dataBytes && stream.byteSize <= dataBytes - stream.offset &&
           stream.byteSize == stride * vertexCount;
}

// 공통 stream(location 0–7)·index·section·bounds를 채운다. streams는 lod의 공통 stream을 담을 칸이
// 있어야 하고(정점 입력 0–7), count는 채운 칸 수다. desc.streams는 호출자가 채운 칸으로 둔다.
// 오류: InvalidArgument(쿠킹 계약 위반 — MakeStaticMeshRenderDesc 설명), 할당 실패.
template <class Lod>
Result<void> FillCommon(const Lod& lod, render::RenderBufferRef bulk, const MeshBounds& bounds,
                        render::RenderVertexStreamDesc* streams, uint32& count,
                        Array<render::RenderMeshSection>& sections,
                        Array<uint32>& sectionMaterialIndices,
                        render::RenderMeshDesc& desc) noexcept {
    const uint64 dataBytes = lod.data.rawBytes;
    const uint32 vertexCount = lod.vertexCount;
    count = 0;
    sections.Clear();
    sectionMaterialIndices.Clear();
    desc = render::RenderMeshDesc{};
    if (vertexCount == 0 || lod.sections.IsEmpty() ||
        lod.texCoords.Size() > render::RenderMeshTexCoordPairs) {
        return Invalid();
    }

    // 위치(Float3 필수)다.
    if (lod.positions.vertexFormat != static_cast<uint32>(graphics::VertexFormat::Float3) ||
        !StreamFits(lod.positions, dataBytes, VertexFormatSize(graphics::VertexFormat::Float3),
                    vertexCount)) {
        return Invalid();
    }

    streams[count++] = {bulk, lod.positions.offset,
                        VertexFormatSize(graphics::VertexFormat::Float3),
                        graphics::VertexFormat::Float3, render::RenderMeshPositionLocation};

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

    streams[count++] = {bulk, lod.tangentBasis.offset, basisElement * 2, basisFormat.Value(),
                        render::RenderMeshTangentLocation};
    streams[count++] = {bulk, lod.tangentBasis.offset + basisElement, basisElement * 2,
                        basisFormat.Value(), render::RenderMeshNormalLocation};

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

        streams[count++] = {bulk, stream.offset, VertexFormatSize(value), value,
                            render::RenderMeshFirstTexCoordLocation + static_cast<uint32>(pair)};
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

        streams[count++] = {bulk, lod.colors.offset, VertexFormatSize(format.Value()),
                            format.Value(), render::RenderMeshColorLocation};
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
    if (auto reserved = sections.TryEnsureCapacity(lod.sections.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = sectionMaterialIndices.TryEnsureCapacity(lod.sections.Size()); !reserved) {
        return reserved;
    }

    for (const MeshRenderSection& section : lod.sections) {
        const uint64 first = section.firstIndex;
        const uint64 sectionIndices = uint64{section.triangleCount} * 3;
        if (first > indexCount || sectionIndices > indexCount - first) {
            sections.Clear();
            sectionMaterialIndices.Clear();
            return Invalid();
        }

        (void)sections.TryPushBack(render::RenderMeshSection{
            section.firstIndex, static_cast<uint32>(sectionIndices), section.disabled,
            section.castShadow, section.visibleInRayTracing});
        (void)sectionMaterialIndices.TryPushBack(section.materialIndex);
    }

    desc.indices = {bulk, indices.offset, indexFormat.Value()};
    desc.sections = sections.View();
    desc.bounds.center = bounds.box.Center();
    desc.bounds.extent = bounds.box.HalfExtents();
    desc.bounds.sphereRadius = bounds.sphereRadius;
    desc.texCoordCount = channels;
    desc.vertexCount = vertexCount;
    return Result<void>::Success();
}

} // namespace rocks::mesh_render_desc
