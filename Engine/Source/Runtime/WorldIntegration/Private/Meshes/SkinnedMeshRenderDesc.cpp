#include <WorldIntegration/Meshes/SkinnedMeshRenderDesc.h>

#include "MeshRenderDescCommon.h"

#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 쿠킹 morph 항목 배치(byte)다: 정점 uint32, 위치 Half4, 법선 Half4.
constexpr uint64 MorphVertexByte = 0;
constexpr uint64 MorphPositionByte = 4;
constexpr uint64 MorphNormalByte = 12;
constexpr uint32 HalfBits = 16;

uint64 AlignUp(uint64 value, uint64 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

uint32 ReadUint32(const uint8* bytes) noexcept {
    uint32 value = 0;
    platform::MemoryCopy(&value, bytes, sizeof(value));
    return value;
}

uint16 ReadHalf(const uint8* bytes, uint32 index) noexcept {
    uint16 value = 0;
    platform::MemoryCopy(&value, bytes + index * sizeof(uint16), sizeof(value));
    return value;
}

uint32 PackHalves(uint16 low, uint16 high) noexcept {
    return static_cast<uint32>(low) | (static_cast<uint32>(high) << HalfBits);
}

static_assert(render::RenderClothMappingBytes == ClothRenderMappingBytes);
static_assert(render::RenderClothInfluencesSingle == ClothRenderInfluencesSingle &&
              render::RenderClothInfluencesMultiple == ClothRenderInfluencesMultiple);

// 천 매핑의 삼각형 꼭짓점 칸 수와 천 ↔ skin 비율 칸 번호다(ClothRenderMapping::sourceIndices).
constexpr uint32 ClothMappingCorners = 3;
constexpr uint32 ClothMappingRatioSlot = 3;

// 천 섹션 하나의 매핑을 훑어 쓰는 시뮬레이션 정점 수(최대 번호 + 1, 최소 1)를 구한다.
uint32 ClothRequiredSimVertices(const uint8* mappings, uint32 vertexCount,
                                uint32 influenceCount) noexcept {
    uint32 required = 1;
    for (uint32 vertex = 0; vertex < vertexCount; ++vertex) {
        const uint8* first = mappings + uint64{vertex} * influenceCount * ClothRenderMappingBytes;
        if (ReadClothRenderMapping(first).sourceIndices[ClothMappingRatioSlot] ==
            ClothRenderMappingSkinOnly) {
            continue;
        }

        for (uint32 influence = 0; influence < influenceCount; ++influence) {
            const ClothRenderMapping mapping =
                ReadClothRenderMapping(first + uint64{influence} * ClothRenderMappingBytes);
            if (mapping.sourceIndices[ClothMappingRatioSlot] == ClothRenderMappingSkinOnly) {
                continue;
            }

            for (uint32 corner = 0; corner < ClothMappingCorners; ++corner) {
                const uint32 needed = static_cast<uint32>(mapping.sourceIndices[corner]) + 1;
                required = required < needed ? needed : required;
            }
        }
    }

    return required;
}

// 영향 stream 하나(번호 또는 가중치)를 location 둘(영향 8개면)로 놓는다.
Result<void> AddInfluenceStreams(const SkinnedRenderLod& lod, const MeshRenderStream& stream,
                                 render::RenderBufferRef bulk, bool indices, uint32 location,
                                 uint32 extraLocation, render::RenderVertexStreamDesc* streams,
                                 uint32& count) noexcept {
    auto format = graphics::VertexFormatFromNumber(stream.vertexFormat);
    if (!format) {
        return mesh_render_desc::Invalid();
    }

    const graphics::VertexFormat value = format.Value();
    const bool valid = indices ? (value == graphics::VertexFormat::UByte4 ||
                                  value == graphics::VertexFormat::UShort4)
                               : (value == graphics::VertexFormat::UByte4Unorm ||
                                  value == graphics::VertexFormat::UShort4Unorm);
    const uint32 elements = lod.influencesPerVertex / render::RenderMeshInfluencesLow;
    const uint32 element = VertexFormatSize(value);
    if (!valid || !mesh_render_desc::StreamFits(stream, lod.data.rawBytes,
                                                uint64{element} * elements, lod.vertexCount)) {
        return mesh_render_desc::Invalid();
    }

    streams[count++] = {bulk, stream.offset, element * elements, value, location};
    if (elements > 1) {
        streams[count++] = {bulk, stream.offset + element, element * elements, value,
                            extraLocation};
    }

    return Result<void>::Success();
}

} // namespace

SkinnedMeshUploadLayout SkinnedMeshUploadLayoutOf(uint64 rawBytes,
                                                  const SkinnedMorphCsr& csr) noexcept {
    SkinnedMeshUploadLayout layout;
    layout.offsetsByte = AlignUp(rawBytes, SkinnedMeshMorphAlignment);
    layout.entriesByte = AlignUp(layout.offsetsByte + csr.offsets.Size() * sizeof(uint32),
                                 SkinnedMeshMorphAlignment);
    layout.totalBytes =
        csr.offsets.IsEmpty() ? rawBytes : layout.entriesByte + csr.entries.Size() * sizeof(uint32);
    return layout;
}

Result<void> BuildSkinnedMorphCsr(const SkinnedRenderLod& lod, Span<const uint8> lodBytes,
                                  SkinnedMorphCsr& out) noexcept {
    out.offsets.Clear();
    out.entries.Clear();
    if (lod.morphTargets.IsEmpty()) {
        return Result<void>::Success();
    }

    const uint32 vertexCount = lod.vertexCount;
    if (vertexCount == 0) {
        return mesh_render_desc::Invalid();
    }

    if (auto sized = out.offsets.TryResize(static_cast<usize>(vertexCount) + 1); !sized) {
        return sized;
    }

    for (uint32& offset : out.offsets) {
        offset = 0;
    }

    // 정점마다 항목 수를 센다(offsets[v + 1]에 둔다).
    uint64 total = 0;
    for (const SkinnedMorphTarget& target : lod.morphTargets) {
        const MeshRenderStream& deltas = target.deltas;
        if (deltas.offset > lodBytes.Size() || deltas.byteSize > lodBytes.Size() - deltas.offset ||
            deltas.byteSize != uint64{target.deltaCount} * SkinnedMorphDeltaBytes) {
            out.offsets.Clear();
            return mesh_render_desc::Invalid();
        }

        for (uint32 entry = 0; entry < target.deltaCount; ++entry) {
            const uint8* bytes =
                lodBytes.Data() + deltas.offset + uint64{entry} * SkinnedMorphDeltaBytes;
            const uint32 vertex = ReadUint32(bytes + MorphVertexByte);
            if (vertex >= vertexCount) {
                out.offsets.Clear();
                return mesh_render_desc::Invalid();
            }

            ++out.offsets[static_cast<usize>(vertex) + 1];
        }

        total += target.deltaCount;
    }

    if (total > 0xFFFF'FFFFull) {
        out.offsets.Clear();
        return mesh_render_desc::Invalid();
    }

    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        out.offsets[vertex + 1] += out.offsets[vertex];
    }

    if (auto sized = out.entries.TryResize(static_cast<usize>(total) * SkinnedMorphCsrEntryWords);
        !sized) {
        out.offsets.Clear();
        return sized;
    }

    // morph 순서대로 채운다(offsets[v]를 정점 v의 cursor로 쓰고 끝나면 한 칸씩 되돌린다 — 한 정점
    // 안 morph 번호 오름차순).
    for (usize morph = 0; morph < lod.morphTargets.Size(); ++morph) {
        const SkinnedMorphTarget& target = lod.morphTargets[morph];
        for (uint32 entry = 0; entry < target.deltaCount; ++entry) {
            const uint8* bytes =
                lodBytes.Data() + target.deltas.offset + uint64{entry} * SkinnedMorphDeltaBytes;
            const uint32 vertex = ReadUint32(bytes + MorphVertexByte);
            const usize slot =
                static_cast<usize>(out.offsets[vertex]++) * SkinnedMorphCsrEntryWords;
            const uint8* position = bytes + MorphPositionByte;
            const uint8* normal = bytes + MorphNormalByte;
            out.entries[slot] = static_cast<uint32>(morph);
            out.entries[slot + 1] = PackHalves(ReadHalf(position, 0), ReadHalf(position, 1));
            out.entries[slot + 2] = PackHalves(ReadHalf(position, 2), ReadHalf(normal, 0));
            out.entries[slot + 3] = PackHalves(ReadHalf(normal, 1), ReadHalf(normal, 2));
        }
    }

    // cursor가 끝난 offsets[v]는 정점 v의 끝(= 원래 offsets[v + 1])이다.
    for (usize vertex = vertexCount; vertex > 0; --vertex) {
        out.offsets[vertex] = out.offsets[vertex - 1];
    }

    out.offsets[0] = 0;
    return Result<void>::Success();
}

Result<void> MakeSkinnedMeshRenderDesc(const SkinnedRenderLod& lod, render::RenderBufferRef bulk,
                                       const SkinnedMeshUploadLayout& layout,
                                       const MeshBounds& bounds,
                                       SkinnedMeshRenderStreams& out) noexcept {
    uint32 count = 0;
    if (auto filled =
            mesh_render_desc::FillCommon(lod, bulk, bounds, out.streams, count, out.sections,
                                         out.sectionMaterialIndices, out.desc);
        !filled) {
        return filled;
    }

    if ((lod.influencesPerVertex != render::RenderMeshInfluencesLow &&
         lod.influencesPerVertex != render::RenderMeshInfluencesHigh) ||
        lod.boneMap.IsEmpty()) {
        return mesh_render_desc::Invalid();
    }

    if (auto added = AddInfluenceStreams(
            lod, lod.boneIndices, bulk, true, render::RenderMeshBoneIndicesLocation,
            render::RenderMeshBoneIndicesExtraLocation, out.streams, count);
        !added) {
        return added;
    }

    if (auto added = AddInfluenceStreams(
            lod, lod.boneWeights, bulk, false, render::RenderMeshBoneWeightsLocation,
            render::RenderMeshBoneWeightsExtraLocation, out.streams, count);
        !added) {
        return added;
    }

    render::RenderMeshDesc& desc = out.desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(out.streams, count);
    desc.boneCount = static_cast<uint32>(lod.boneMap.Size());
    desc.influencesPerVertex = lod.influencesPerVertex;
    if (!lod.morphTargets.IsEmpty()) {
        if (layout.offsetsByte % render::RenderMorphOffsetBytes != 0 ||
            layout.entriesByte % render::RenderMorphEntryBytes != 0 ||
            layout.offsetsByte < lod.data.rawBytes) {
            return mesh_render_desc::Invalid();
        }

        desc.morphTargetCount = static_cast<uint32>(lod.morphTargets.Size());
        desc.morphOffsets = {bulk, layout.offsetsByte};
        desc.morphEntries = {bulk, layout.entriesByte};
    }

    return Result<void>::Success();
}

Result<void> MakeSkinnedClothRenderSections(const SkinnedRenderLod& lod, Span<const uint8> lodBytes,
                                            render::RenderBufferRef bulk,
                                            SkinnedMeshRenderStreams& out) noexcept {
    out.clothSections.Clear();
    out.desc.clothSections = {};
    if (auto reserved = out.clothSections.TryEnsureCapacity(lod.clothSections.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < lod.clothSections.Size(); ++index) {
        const SkinnedClothSection& cloth = lod.clothSections[index];
        const bool ordered =
            index == 0 || cloth.sectionIndex > lod.clothSections[index - 1].sectionIndex;
        if (!ordered || cloth.sectionIndex >= lod.sections.Size() ||
            (cloth.influenceCount != render::RenderClothInfluencesSingle &&
             cloth.influenceCount != render::RenderClothInfluencesMultiple)) {
            out.clothSections.Clear();
            return mesh_render_desc::Invalid();
        }

        const MeshRenderSection& section = lod.sections[cloth.sectionIndex];
        const MeshRenderStream& mappings = cloth.mappings;
        if (section.triangleCount == 0 || section.minVertex > section.maxVertex ||
            section.maxVertex >= lod.vertexCount) {
            out.clothSections.Clear();
            return mesh_render_desc::Invalid();
        }

        const uint32 vertexCount = section.maxVertex - section.minVertex + 1;
        const uint64 bytes =
            uint64{vertexCount} * cloth.influenceCount * render::RenderClothMappingBytes;
        if (mappings.offset > lodBytes.Size() ||
            mappings.byteSize > lodBytes.Size() - mappings.offset || mappings.byteSize != bytes ||
            mappings.offset % render::RenderClothMappingAlignment != 0) {
            out.clothSections.Clear();
            return mesh_render_desc::Invalid();
        }

        render::RenderMeshClothSection result;
        result.section = cloth.sectionIndex;
        result.dataIndex = cloth.dataIndex;
        result.firstVertex = section.minVertex;
        result.vertexCount = vertexCount;
        result.influenceCount = cloth.influenceCount;
        result.requiredSimVertices = ClothRequiredSimVertices(lodBytes.Data() + mappings.offset,
                                                              vertexCount, cloth.influenceCount);
        result.mappingsBuffer = bulk;
        result.mappingsOffset = mappings.offset;
        (void)out.clothSections.TryPushBack(result);
    }

    out.desc.clothSections = out.clothSections.View();
    return Result<void>::Success();
}

} // namespace rocks
