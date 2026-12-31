#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>

#include "../Common/MeshRenderLodChecks.h"
#include "Clothing/SkeletalClothingRefs.h"

// 스킨 메시 로드 검증과 확장 bounds다(Docs/Design/MeshAnimationAssets 6.7.1절 7). 공통 LOD 검사는
// MeshRenderLodChecks.h다.
namespace rocks {
namespace {

using graphics::VertexFormat;

// 영향 원소 하나(4칸)의 칸 수다.
constexpr uint32 InfluencesPerElement = MeshCookedInfluencesLow;

bool IsValidInfluenceCount(uint32 count) noexcept {
    return count == MeshCookedInfluencesLow || count == MeshCookedInfluencesHigh;
}

// 진단에 target·프로필 번호를 담는다(attribute — 기본 영향은 MeshNoAttribute).
Result<void> CorruptAt(MeshDiagnostic* failure, MeshIssue issue, uint32 lod, uint64 count,
                       uint32 attribute) noexcept {
    auto failed = mesh_render_checks::Corrupt(failure, issue, lod, count);
    if (failure != nullptr) {
        failure->attribute = attribute;
    }

    return failed;
}

// bone map 크기로 정해지는 영향 번호 형식이다(6.3절).
VertexFormat ExpectedIndexFormat(usize boneMapSize) noexcept {
    return boneMapSize <= MeshBoneIndex8Limit ? VertexFormat::UByte4 : VertexFormat::UShort4;
}

bool IsWeightFormat(uint32 number) noexcept {
    VertexFormat format = VertexFormat::Float1;
    return mesh_render_checks::DecodeFormat(number, format) &&
           (format == VertexFormat::UByte4Unorm || format == VertexFormat::UShort4Unorm);
}

// 스킨 stream hook이다(공통 형식·크기·구간 검사 사이에 끼운다 — MeshRenderLodChecks.h).
class SkinnedStreams {
public:
    SkinnedStreams(const SkinnedRenderLod& lod, uint32 index, MeshDiagnostic* failure) noexcept
        : lod_(lod), index_(index), failure_(failure) {
    }

    Result<void> Formats() const noexcept {
        if (!IsValidInfluenceCount(lod_.influencesPerVertex)) {
            return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderInfluenceLayout, index_);
        }

        const uint32 indexFormat =
            graphics::VertexFormatNumber(ExpectedIndexFormat(lod_.boneMap.Size()));
        if (lod_.boneIndices.vertexFormat != indexFormat ||
            !IsWeightFormat(lod_.boneWeights.vertexFormat)) {
            return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderInfluenceLayout, index_);
        }

        for (usize profile = 0; profile < lod_.skinWeightProfiles.Size(); ++profile) {
            const SkinWeightProfileRenderLod& value = lod_.skinWeightProfiles[profile];
            if (value.boneIndices.vertexFormat != indexFormat ||
                value.boneWeights.vertexFormat != lod_.boneWeights.vertexFormat) {
                return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderSkinWeightProfile,
                                                   index_, profile);
            }
        }

        for (usize target = 0; target < lod_.morphTargets.Size(); ++target) {
            if (lod_.morphTargets[target].deltas.vertexFormat != MeshRenderStreamNone) {
                return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderMorphTarget, index_,
                                                   target);
            }
        }

        for (usize cloth = 0; cloth < lod_.clothSections.Size(); ++cloth) {
            if (lod_.clothSections[cloth].mappings.vertexFormat != MeshRenderStreamNone) {
                return CorruptAt(failure_, MeshIssue::RenderClothSection, index_, 0,
                                 static_cast<uint32>(cloth));
            }
        }

        return Result<void>::Success();
    }

    Result<void> Sizes() const noexcept {
        const uint64 elements = lod_.influencesPerVertex / InfluencesPerElement;
        const uint64 indexBytes = graphics::VertexFormatSize(
            graphics::VertexFormatFromNumber(lod_.boneIndices.vertexFormat).Value());
        const uint64 weightBytes = graphics::VertexFormatSize(
            graphics::VertexFormatFromNumber(lod_.boneWeights.vertexFormat).Value());
        const uint64 vertices = lod_.vertexCount;
        if (!mesh_render_checks::SizeMatches(lod_.boneIndices, vertices, indexBytes, elements) ||
            !mesh_render_checks::SizeMatches(lod_.boneWeights, vertices, weightBytes, elements)) {
            return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderStreamSize, index_);
        }

        for (usize profile = 0; profile < lod_.skinWeightProfiles.Size(); ++profile) {
            const SkinWeightProfileRenderLod& value = lod_.skinWeightProfiles[profile];
            if (value.boneIndices.byteSize != lod_.boneIndices.byteSize ||
                value.boneWeights.byteSize != lod_.boneWeights.byteSize) {
                return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderSkinWeightProfile,
                                                   index_, profile);
            }
        }

        for (usize target = 0; target < lod_.morphTargets.Size(); ++target) {
            const SkinnedMorphTarget& value = lod_.morphTargets[target];
            if (!mesh_render_checks::SizeMatches(value.deltas, value.deltaCount,
                                                 SkinnedMorphDeltaBytes, 1)) {
                return mesh_render_checks::Corrupt(failure_, MeshIssue::RenderMorphTarget, index_,
                                                   target);
            }
        }

        return Result<void>::Success();
    }

    bool Walk(mesh_render_checks::StreamWalk& walk) const noexcept {
        if (!walk.Next(lod_.boneIndices) || !walk.Next(lod_.boneWeights)) {
            return false;
        }

        for (const SkinWeightProfileRenderLod& value : lod_.skinWeightProfiles) {
            if (!walk.Next(value.boneIndices) || !walk.Next(value.boneWeights)) {
                return false;
            }
        }

        for (const SkinnedMorphTarget& value : lod_.morphTargets) {
            if (!walk.Next(value.deltas)) {
                return false;
            }
        }

        for (const SkinnedClothSection& value : lod_.clothSections) {
            if (!walk.Next(value.mappings)) {
                return false;
            }
        }

        return true;
    }

private:
    const SkinnedRenderLod& lod_;
    uint32 index_;
    MeshDiagnostic* failure_;
};

// data가 빈 LOD는 스킨 stream도 모두 비고 influencesPerVertex가 0이다.
Result<void> ValidateStreamlessSkin(const SkinnedRenderLod& lod, uint32 index,
                                    MeshDiagnostic* failure) noexcept {
    if (lod.influencesPerVertex != 0 || !mesh_render_checks::IsEmptyStream(lod.boneIndices) ||
        !mesh_render_checks::IsEmptyStream(lod.boneWeights)) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderInfluenceLayout, index);
    }

    for (usize profile = 0; profile < lod.skinWeightProfiles.Size(); ++profile) {
        const SkinWeightProfileRenderLod& value = lod.skinWeightProfiles[profile];
        if (!mesh_render_checks::IsEmptyStream(value.boneIndices) ||
            !mesh_render_checks::IsEmptyStream(value.boneWeights)) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderSkinWeightProfile, index,
                                               profile);
        }
    }

    for (usize target = 0; target < lod.morphTargets.Size(); ++target) {
        if (lod.morphTargets[target].deltaCount != 0 ||
            !mesh_render_checks::IsEmptyStream(lod.morphTargets[target].deltas)) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderMorphTarget, index,
                                               target);
        }
    }

    for (usize cloth = 0; cloth < lod.clothSections.Size(); ++cloth) {
        if (!mesh_render_checks::IsEmptyStream(lod.clothSections[cloth].mappings)) {
            return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0,
                             static_cast<uint32>(cloth));
        }
    }

    return Result<void>::Success();
}

// list가 엄격 증가하고 모두 < boneCount인지다.
Result<void> ValidateBoneList(const Array<uint16>& list, usize boneCount, uint32 index,
                              MeshDiagnostic* failure) noexcept {
    for (usize position = 0; position < list.Size(); ++position) {
        if (list[position] >= boneCount || (position > 0 && list[position] <= list[position - 1])) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderBoneMap, index, position);
        }
    }

    return Result<void>::Success();
}

bool IsClothRenderInfluenceCount(uint32 count) noexcept {
    return count == ClothRenderInfluencesSingle || count == ClothRenderInfluencesMultiple;
}

// 천 섹션이 쓰는 천 LOD가 그 천의 lodMap[LOD]와 같고 범위 안이며, 그 sim 메시의 위치 수 = 법선
// 수인지다(천 렌더러가 둘을 같은 번호로 읽는다 — 7.7.4절 4).
bool IsClothLodForMeshLod(const ClothingData& data, uint32 lodIndex, uint32 clothLod) noexcept {
    return lodIndex < data.lodMap.Size() && data.lodMap[lodIndex] >= 0 &&
           static_cast<uint32>(data.lodMap[lodIndex]) == clothLod && clothLod < data.lods.Size() &&
           data.lods[clothLod].simMesh.positions.Size() ==
               data.lods[clothLod].simMesh.normals.Size();
}

// 두 섹션의 정점 구간이 겹치는지다.
bool ClothSectionRangesOverlap(const MeshRenderSection& left,
                               const MeshRenderSection& right) noexcept {
    return left.minVertex <= right.maxVertex && right.minVertex <= left.maxVertex;
}

// 천 섹션 구조다(Docs/Design/ClothSimulation 7.7.4절 1–7 — 섹션 검사 뒤라 섹션 범위는 맞다).
Result<void> ValidateClothSections(const SkinnedRenderLod& lod, uint32 index, bool streams,
                                   const SkeletalClothingRefs& clothing,
                                   MeshDiagnostic* failure) noexcept {
    for (usize position = 0; position < lod.clothSections.Size(); ++position) {
        const SkinnedClothSection& cloth = lod.clothSections[position];
        const auto attribute = static_cast<uint32>(position);
        const bool ordered =
            position == 0 || cloth.sectionIndex > lod.clothSections[position - 1].sectionIndex;
        if (cloth.sectionIndex >= lod.sections.Size() || !ordered ||
            lod.sections[cloth.sectionIndex].triangleCount == 0 ||
            cloth.dataIndex >= clothing.Size()) {
            return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0, attribute);
        }

        for (usize earlier = 0; earlier < position; ++earlier) {
            if (lod.clothSections[earlier].dataIndex == cloth.dataIndex) {
                return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0, attribute);
            }
        }

        if (!IsClothLodForMeshLod(clothing[cloth.dataIndex], index, cloth.clothLod) ||
            !IsClothRenderInfluenceCount(cloth.influenceCount)) {
            return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0, attribute);
        }

        const MeshRenderSection& section = lod.sections[cloth.sectionIndex];
        for (usize other = 0; other < lod.sections.Size(); ++other) {
            const MeshRenderSection& value = lod.sections[other];
            if (other != cloth.sectionIndex && value.triangleCount > 0 &&
                ClothSectionRangesOverlap(section, value)) {
                return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0, attribute);
            }
        }

        const uint64 mappings =
            (uint64{section.maxVertex} - section.minVertex + 1) * cloth.influenceCount;
        if (streams && !mesh_render_checks::SizeMatches(cloth.mappings, mappings,
                                                        ClothRenderMappingBytes, 1)) {
            return CorruptAt(failure, MeshIssue::RenderClothSection, index, 0, attribute);
        }
    }

    return Result<void>::Success();
}

bool IsClothMappingFinite(const ClothRenderMapping& mapping) noexcept {
    const Vec4* vectors[] = {&mapping.positionBaryCoordsAndDist, &mapping.normalBaryCoordsAndDist,
                             &mapping.tangentBaryCoordsAndDist};
    for (const Vec4* value : vectors) {
        if (!mesh_render_checks::RenderFiniteValue(value->x) ||
            !mesh_render_checks::RenderFiniteValue(value->y) ||
            !mesh_render_checks::RenderFiniteValue(value->z) ||
            !mesh_render_checks::RenderFiniteValue(value->w)) {
            return false;
        }
    }

    return mesh_render_checks::RenderFiniteValue(mapping.weight);
}

// 천 섹션 bulk다(7.7.5절): 섹션 index가 섹션 정점 구간 안, 매핑의 천 정점 번호·유한 float·채움 0.
Result<void> ValidateClothSectionValues(const SkinnedRenderLod& lod, uint32 lodIndex,
                                        const SkeletalClothingRefs& clothing,
                                        Span<const uint8> data, MeshDiagnostic* failure) noexcept {
    const graphics::IndexFormat format = graphics::IndexFormatFromNumber(lod.indexFormat).Value();
    const bool wide = format == graphics::IndexFormat::UInt32;
    const uint64 width = graphics::IndexFormatSize(format);
    const uint8* indices = data.Data() + lod.indices.offset;
    for (usize position = 0; position < lod.clothSections.Size(); ++position) {
        const SkinnedClothSection& cloth = lod.clothSections[position];
        const auto attribute = static_cast<uint32>(position);
        const MeshRenderSection& section = lod.sections[cloth.sectionIndex];
        const uint64 first = section.firstIndex;
        const uint64 end =
            first + uint64{section.triangleCount} * mesh_render_checks::IndicesPerTriangle;
        for (uint64 at = first; at < end; ++at) {
            const uint8* bytes = indices + at * width;
            const uint32 vertex =
                wide ? LoadLittleEndian<uint32>(bytes) : LoadLittleEndian<uint16>(bytes);
            if (vertex < section.minVertex || vertex > section.maxVertex) {
                return CorruptAt(failure, MeshIssue::RenderClothSection, lodIndex, at, attribute);
            }
        }

        const usize clothVertices =
            clothing[cloth.dataIndex].lods[cloth.clothLod].simMesh.positions.Size();
        const uint64 count = cloth.mappings.byteSize / ClothRenderMappingBytes;
        const uint8* mappings = data.Data() + cloth.mappings.offset;
        for (uint64 at = 0; at < count; ++at) {
            const uint8* bytes = mappings + at * ClothRenderMappingBytes;
            const ClothRenderMapping mapping = ReadClothRenderMapping(bytes);
            bool valid = IsClothMappingFinite(mapping) && IsClothRenderMappingPaddingZero(bytes);
            if (valid && mapping.sourceIndices[ClothRenderMappingIndexSlots - 1] !=
                             ClothRenderMappingSkinOnly) {
                for (uint32 slot = 0; slot + 1 < ClothRenderMappingIndexSlots; ++slot) {
                    valid = valid && mapping.sourceIndices[slot] < clothVertices;
                }
            }

            if (!valid) {
                return CorruptAt(failure, MeshIssue::RenderClothMapping, lodIndex, at, attribute);
            }
        }
    }

    return Result<void>::Success();
}

// 영향 stream의 번호 < bone map 크기, 정점마다 가중치 합이 형식의 합인지다.
Result<void> ValidateInfluenceValues(const SkinnedRenderLod& lod, const MeshRenderStream& indices,
                                     const MeshRenderStream& weights, Span<const uint8> data,
                                     uint32 lodIndex, uint32 attribute,
                                     MeshDiagnostic* failure) noexcept {
    const bool wideIndex =
        indices.vertexFormat == graphics::VertexFormatNumber(VertexFormat::UShort4);
    const bool wideWeight =
        weights.vertexFormat == graphics::VertexFormatNumber(VertexFormat::UShort4Unorm);
    const uint64 indexWidth = wideIndex ? sizeof(uint16) : sizeof(uint8);
    const uint64 weightWidth = wideWeight ? sizeof(uint16) : sizeof(uint8);
    const uint32 total = wideWeight ? uint32{BoneWeightTotal} : uint32{SkinWeightTotal8};
    const uint64 slots = lod.influencesPerVertex;
    const uint8* indexBytes = data.Data() + indices.offset;
    const uint8* weightBytes = data.Data() + weights.offset;
    for (uint64 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        uint32 sum = 0;
        for (uint64 slot = 0; slot < slots; ++slot) {
            const uint64 at = vertex * slots + slot;
            const uint32 bone =
                wideIndex ? LoadLittleEndian<uint16>(indexBytes + at * indexWidth) : indexBytes[at];
            const uint32 weight = wideWeight
                                      ? LoadLittleEndian<uint16>(weightBytes + at * weightWidth)
                                      : weightBytes[at];
            // 빈 칸(가중치 0)은 번호 0이다 — 그 밖의 번호는 bone map 안이어야 한다.
            if (bone >= lod.boneMap.Size() && !(bone == 0 && weight == 0)) {
                return CorruptAt(failure, MeshIssue::RenderBoneIndexValue, lodIndex, at, attribute);
            }

            sum += weight;
        }

        if (sum != total) {
            return CorruptAt(failure, MeshIssue::RenderSkinWeightSum, lodIndex, vertex, attribute);
        }
    }

    return Result<void>::Success();
}

// LOD의 삼각형 수다(data 있는 LOD는 index stream 길이로, 없으면 0 — 검증한 stream).
uint64 SkinnedLodTriangleCount(const SkinnedRenderLod& lod) noexcept {
    if (lod.data.IsEmpty()) {
        return 0;
    }

    const uint64 width =
        graphics::IndexFormatSize(graphics::IndexFormatFromNumber(lod.indexFormat).Value());
    return lod.indices.byteSize / width / mesh_render_checks::IndicesPerTriangle;
}

// 엄격 오름차순이고 [0, limit) 안인지다.
bool IsAscendingWithin(const Array<int32>& values, uint64 limit) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        const int32 value = values[index];
        if (value < 0 || static_cast<uint64>(value) >= limit ||
            (index > 0 && value <= values[index - 1])) {
            return false;
        }
    }

    return true;
}

// 쿠킹 표본 표다(Docs/Design/Plume 9.21.7절): LOD 전체 표는 비었거나 data 있는 LOD에서 원소 수 =
// 삼각형 수, 영역은 LOD 번호·삼각형 수·목록·표가 맞는다. 스트림 검사를 통과한 LOD만 받는다.
Result<void> ValidateSkinnedSampling(const SkeletalMeshRenderData& renderData,
                                     MeshDiagnostic* failure) noexcept {
    const usize lodCount = renderData.lods.Size();
    for (usize lodIndex = 0; lodIndex < lodCount; ++lodIndex) {
        const SkinnedRenderLod& lod = renderData.lods[lodIndex];
        const MeshAliasTableData& table = lod.areaWeightedSampling;
        const uint64 triangles = SkinnedLodTriangleCount(lod);
        const bool valid = table.probabilities.IsEmpty()
                               ? IsValidMeshAliasTable(table, 0)
                               : !lod.data.IsEmpty() && IsValidMeshAliasTable(table, triangles);
        if (!valid) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderAreaSampling,
                                               static_cast<uint32>(lodIndex), triangles);
        }
    }

    for (usize regionIndex = 0; regionIndex < renderData.samplingRegions.Size(); ++regionIndex) {
        const SkeletalMeshRegionSampling& region = renderData.samplingRegions[regionIndex];
        const auto index = static_cast<uint32>(regionIndex);
        if (region.lod == -1) {
            if (region.lodTriangleCount != 0 || !region.triangles.IsEmpty() ||
                !region.vertices.IsEmpty() || !IsValidMeshAliasTable(region.areaWeighted, 0)) {
                return mesh_render_checks::Corrupt(failure, MeshIssue::RenderRegionSampling, index);
            }

            continue;
        }

        if (region.lod < 0 || static_cast<usize>(region.lod) >= lodCount) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderRegionSampling, index);
        }

        const SkinnedRenderLod& lod = renderData.lods[static_cast<usize>(region.lod)];
        const uint64 triangles = SkinnedLodTriangleCount(lod);
        const bool tableValid =
            region.areaWeighted.probabilities.IsEmpty()
                ? IsValidMeshAliasTable(region.areaWeighted, 0)
                : IsValidMeshAliasTable(region.areaWeighted, region.triangles.Size());
        if (lod.data.IsEmpty() || region.lodTriangleCount != triangles ||
            !IsAscendingWithin(region.triangles, triangles) ||
            !IsAscendingWithin(region.vertices, lod.vertexCount) || !tableValid) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderRegionSampling, index);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateSkeletalRenderData(const SkeletalMeshRenderData& renderData, usize boneCount,
                                        const SkeletalClothingRefs& clothing,
                                        MeshDiagnostic* failure) noexcept {
    if (renderData.lods.Size() > SkeletalMeshMaxLods) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderLodCount, MeshNoIndex);
    }

    if (auto bounds =
            mesh_render_checks::ValidateBounds(renderData.box, renderData.sphereRadius, failure);
        !bounds) {
        return bounds;
    }

    for (usize lodIndex = 0; lodIndex < renderData.lods.Size(); ++lodIndex) {
        const SkinnedRenderLod& lod = renderData.lods[lodIndex];
        const auto index = static_cast<uint32>(lodIndex);
        const bool streams = !lod.data.IsEmpty();
        Result<void> streamed = Result<void>::Success();
        if (streams) {
            streamed = mesh_render_checks::ValidateStreams(lod, index, failure,
                                                           SkinnedStreams(lod, index, failure));
        } else {
            streamed = mesh_render_checks::ValidateStreamlessLod(lod, index, failure);
            if (streamed) {
                streamed = ValidateStreamlessSkin(lod, index, failure);
            }
        }

        if (!streamed) {
            return streamed;
        }

        if (auto sections = mesh_render_checks::ValidateSections(lod, index, streams, failure);
            !sections) {
            return sections;
        }

        if (auto map = ValidateBoneList(lod.boneMap, boneCount, index, failure); !map) {
            return map;
        }

        if (auto required = ValidateBoneList(lod.requiredBones, boneCount, index, failure);
            !required) {
            return required;
        }

        if (auto cloth = ValidateClothSections(lod, index, streams, clothing, failure); !cloth) {
            return cloth;
        }
    }

    return ValidateSkinnedSampling(renderData, failure);
}

Result<void> ValidateSkinnedLodBulk(const SkinnedRenderLod& lod, uint32 lodIndex,
                                    const SkeletalClothingRefs& clothing, Span<const uint8> data,
                                    MeshDiagnostic* failure) noexcept {
    // data가 빈 LOD(장치 없는 프로파일)는 읽을 byte가 없다.
    if (lod.data.IsEmpty()) {
        if (!data.IsEmpty()) {
            return mesh_render_checks::Corrupt(failure, MeshIssue::RenderStreamRange, lodIndex);
        }

        return Result<void>::Success();
    }

    if (auto indices = mesh_render_checks::ValidateIndexValues(lod, lodIndex, data, failure);
        !indices) {
        return indices;
    }

    if (auto base = ValidateInfluenceValues(lod, lod.boneIndices, lod.boneWeights, data, lodIndex,
                                            MeshNoAttribute, failure);
        !base) {
        return base;
    }

    for (usize index = 0; index < lod.skinWeightProfiles.Size(); ++index) {
        const SkinWeightProfileRenderLod& profile = lod.skinWeightProfiles[index];
        if (auto checked =
                ValidateInfluenceValues(lod, profile.boneIndices, profile.boneWeights, data,
                                        lodIndex, static_cast<uint32>(index), failure);
            !checked) {
            return checked;
        }
    }

    for (usize index = 0; index < lod.morphTargets.Size(); ++index) {
        const SkinnedMorphTarget& target = lod.morphTargets[index];
        const uint8* bytes = data.Data() + target.deltas.offset;
        for (uint32 delta = 0; delta < target.deltaCount; ++delta) {
            const uint32 vertex = LoadLittleEndian<uint32>(bytes + delta * SkinnedMorphDeltaBytes);
            const uint32 previous =
                delta == 0 ? 0
                           : LoadLittleEndian<uint32>(bytes + (delta - 1) * SkinnedMorphDeltaBytes);
            if (vertex >= lod.vertexCount || (delta > 0 && vertex <= previous)) {
                return CorruptAt(failure, MeshIssue::RenderMorphVertex, lodIndex, delta,
                                 static_cast<uint32>(index));
            }
        }
    }

    return ValidateClothSectionValues(lod, lodIndex, clothing, data, failure);
}

} // namespace

Result<void> ValidateSkeletalMeshRenderData(const SkeletalMeshRenderData& renderData,
                                            usize boneCount,
                                            const StructRefArray<ClothingData>& clothing,
                                            MeshDiagnostic* failure) noexcept {
    return ValidateSkeletalRenderData(renderData, boneCount, SkeletalClothingRefs(clothing),
                                      failure);
}

Result<void> ValidateSkeletalMeshRenderData(const SkeletalMeshRenderData& renderData,
                                            usize boneCount,
                                            Span<const ClothingData* const> clothing,
                                            MeshDiagnostic* failure) noexcept {
    return ValidateSkeletalRenderData(renderData, boneCount, SkeletalClothingRefs(clothing),
                                      failure);
}

Result<void> ValidateSkinnedRenderLodBulk(const SkinnedRenderLod& lod, uint32 lodIndex,
                                          const StructRefArray<ClothingData>& clothing,
                                          Span<const uint8> data,
                                          MeshDiagnostic* failure) noexcept {
    return ValidateSkinnedLodBulk(lod, lodIndex, SkeletalClothingRefs(clothing), data, failure);
}

Result<void> ValidateSkinnedRenderLodBulk(const SkinnedRenderLod& lod, uint32 lodIndex,
                                          Span<const ClothingData* const> clothing,
                                          Span<const uint8> data,
                                          MeshDiagnostic* failure) noexcept {
    return ValidateSkinnedLodBulk(lod, lodIndex, SkeletalClothingRefs(clothing), data, failure);
}

Result<void> ValidateSkeletalMesh(const SkeletalMesh& mesh, Allocator& scratch,
                                  MeshDiagnostic* failure) noexcept {
    SkeletonDiagnostic bones;
    if (auto valid = ValidateBoneHierarchy(mesh.bones, scratch, &bones); !valid) {
        if (bones.code == AssetDiagnosticCode::None) {
            return valid;
        }

        const uint32 bone = bones.index == SkeletonNoIndex ? MeshNoIndex : bones.index;
        return mesh_render_checks::Corrupt(failure, MeshIssue::InvalidBoneHierarchy, bone);
    }

    if (auto clothing = ValidateSkeletalMeshClothing(mesh, failure); !clothing) {
        return clothing;
    }

    // 쿠킹 LOD가 있으면 inverse-bind는 본마다 행렬 하나, 없으면(에디터 패키지) 빈다.
    const uint64 boneCount = mesh.bones.bones.Size();
    const uint64 expected =
        mesh.renderData.lods.IsEmpty() ? 0 : boneCount * SkinnedInverseBindMatrixBytes;
    const BulkDataRef& binds = mesh.renderData.inverseBindMatrices;
    if (binds.rawBytes != expected || binds.IsEmpty() != (expected == 0)) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderInverseBind, MeshNoIndex);
    }

    if (auto render = ValidateSkeletalMeshRenderData(mesh.renderData, mesh.bones.bones.Size(),
                                                     mesh.clothing, failure);
        !render) {
        return render;
    }

    // 쿠킹 영역은 메시 영역과 같은 차례·같은 수다. 장치 없는 프로파일·에디터 패키지는 빈다.
    const usize cookedRegions = mesh.renderData.samplingRegions.Size();
    if (cookedRegions != 0 && cookedRegions != mesh.samplingRegions.Size()) {
        return mesh_render_checks::Corrupt(failure, MeshIssue::RenderRegionSampling,
                                           static_cast<uint32>(cookedRegions));
    }

    const bool hasLod = !mesh.renderData.lods.IsEmpty();
    const usize sections = hasLod ? mesh.renderData.lods[0].sections.Size() : 0;
    const usize mapped = hasLod ? mesh.renderData.lods[0].boneMap.Size() : 0;
    return ValidateMeshPolyte(mesh.polyte, sections, mapped, failure);
}

MeshBounds SkeletalMeshExtendedBounds(const SkeletalMesh& mesh) noexcept {
    // UE USkeletalMesh::CalculateExtendedBounds(SkeletalMesh.cpp:548)는 확장이 0이어도 늘 상자로
    // 다시 만든다(FBoxSphereBounds(FBox) — 반지름 = 반 대각선 길이). 정적 메시와 다르다.
    MeshBounds bounds;
    const Vec3d& positive = mesh.positiveBoundsExtension;
    const Vec3d& negative = mesh.negativeBoundsExtension;
    const Box<double>& box = mesh.renderData.box;
    bounds.box.min = Vec3d(box.min.x - negative.x, box.min.y - negative.y, box.min.z - negative.z);
    bounds.box.max = Vec3d(box.max.x + positive.x, box.max.y + positive.y, box.max.z + positive.z);
    const double halfX = (bounds.box.max.x - bounds.box.min.x) * 0.5;
    const double halfY = (bounds.box.max.y - bounds.box.min.y) * 0.5;
    const double halfZ = (bounds.box.max.z - bounds.box.min.z) * 0.5;
    bounds.sphereRadius = math::Sqrt(halfX * halfX + halfY * halfY + halfZ * halfZ);
    return bounds;
}

} // namespace rocks
