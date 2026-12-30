#pragma once

#include <Base/Endian.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Platform/Memory.h>

// 시험용 쿠킹 스킨 LOD 하나와 그 bulk byte다(Mesh·WorldIntegration 시험이 함께 쓴다 — per-poly 원천
// PhysicsModule 9.9.1절 PH9e2a). 정점 넷(위치 (v, 2v + 0.5, -3v)), 삼각형 둘 {0, 1, 2}·{2, 1, 3}을
// 섹션 둘(머티리얼 2·5)에 하나씩 둔다(reversedSections면 섹션 0이 index 3부터 — firstIndex를 따라
// 읽는지 본다). 정점마다 영향 칸: 칸 0 = (마지막 bone map 칸, 큰 가중치), 칸 1 = (칸 0, 작은
// 가중치), 나머지 = (칸 0, 가중치 0). bone map은 칸 s → 뼈 base + s다(엄격 증가).
// ValidateSkeletalMeshRenderData(뼈 수 boneMapBase + boneMapSize)와 ValidateSkinnedRenderLodBulk를
// 통과한다.
namespace rocks::mesh_test {

struct SkinnedLodBytesShape {
    // 32비트 index(아니면 16비트)다.
    bool wideIndices = false;
    // 16비트 가중치(UShort4Unorm, 아니면 UByte4Unorm)다.
    bool wideWeights = false;
    // bone map 크기다(MeshBoneIndex8Limit보다 크면 영향 번호가 UShort4).
    usize boneMapSize = 2;
    // bone map 첫 칸의 뼈 번호다(0이 아니어야 가중치 0 칸의 뼈 0과 구분된다).
    uint16 boneMapBase = 1;
    // 정점당 영향 칸 수다(MeshCookedInfluencesLow 또는 MeshCookedInfluencesHigh).
    uint32 influences = MeshCookedInfluencesLow;
    // 섹션 순서를 index 순서와 반대로 둔다.
    bool reversedSections = false;
};

inline constexpr uint32 SkinnedLodTestVertices = 4;
inline constexpr usize SkinnedLodTestTriangleCount = 2;
inline constexpr usize SkinnedLodTestCorners = 3;
inline constexpr usize SkinnedLodTestIndexCount =
    SkinnedLodTestTriangleCount * SkinnedLodTestCorners;
inline constexpr uint32 SkinnedLodTestTriangles[SkinnedLodTestIndexCount] = {0, 1, 2, 2, 1, 3};
// 섹션마다 머티리얼 슬롯이다(섹션 순서).
inline constexpr uint32 SkinnedLodTestMaterials[SkinnedLodTestTriangleCount] = {2, 5};
// 칸 0·1의 가중치다(8비트 합 255, 16비트 합 65535).
inline constexpr uint16 SkinnedLodTestHeavy8 = 200;
inline constexpr uint16 SkinnedLodTestLight8 = 55;
inline constexpr uint16 SkinnedLodTestHeavy16 = 60000;
inline constexpr uint16 SkinnedLodTestLight16 = 5535;
// 위치 성분 수와 stream 원소 byte 수다(Float3·Byte4Snorm tangent 둘·Half2 UV).
inline constexpr uint32 SkinnedLodTestAxes = 3;
inline constexpr uint64 SkinnedLodTestPositionBytes = SkinnedLodTestAxes * sizeof(float);
inline constexpr uint64 SkinnedLodTestTangentBytes = 8;
inline constexpr uint64 SkinnedLodTestUvBytes = 4;

inline uint64 SkinnedLodTestAlign(uint64 value) noexcept {
    return (value + MeshRenderStreamAlignment - 1) & ~(MeshRenderStreamAlignment - 1);
}

inline float SkinnedLodTestPosition(uint32 vertex, uint32 axis) noexcept {
    const auto value = static_cast<float>(vertex);
    return axis == 0 ? value : axis == 1 ? 2.0f * value + 0.5f : -3.0f * value;
}

// 섹션 section이 쓰는 원래 삼각형 번호다.
inline usize SkinnedLodTestSectionTriangle(const SkinnedLodBytesShape& shape,
                                           usize section) noexcept {
    return shape.reversedSections ? SkinnedLodTestTriangleCount - 1 - section : section;
}

// 꺼낸 원천의 기대 index다(섹션 순서, v0·v1을 바꾼 순서 — UE bFlipNormals).
inline void SkinnedLodTestFlippedIndices(const SkinnedLodBytesShape& shape,
                                         uint32 (&out)[SkinnedLodTestIndexCount]) noexcept {
    for (usize section = 0; section < SkinnedLodTestTriangleCount; ++section) {
        const uint32* source =
            SkinnedLodTestTriangles +
            SkinnedLodTestSectionTriangle(shape, section) * SkinnedLodTestCorners;
        uint32* target = out + section * SkinnedLodTestCorners;
        target[0] = source[1];
        target[1] = source[0];
        target[2] = source[2];
    }
}

// lod를 채우고 bytes를 그 bulk(data.bulkId 1)로 만든다. 오류는 할당 실패뿐이다(false).
inline bool BuildSkinnedLodBytes(SkinnedRenderLod& lod, Array<uint8>& bytes,
                                 const SkinnedLodBytesShape& shape) noexcept {
    using graphics::VertexFormat;
    lod.vertexCount = SkinnedLodTestVertices;
    lod.influencesPerVertex = shape.influences;
    uint64 offset = 0;
    auto place = [&](MeshRenderStream& stream, uint32 format, uint64 size) noexcept {
        offset = SkinnedLodTestAlign(offset);
        stream.vertexFormat = format;
        stream.offset = offset;
        stream.byteSize = size;
        offset += size;
    };

    const uint64 vertices = SkinnedLodTestVertices;
    place(lod.positions, graphics::VertexFormatNumber(VertexFormat::Float3),
          vertices * SkinnedLodTestPositionBytes);
    place(lod.tangentBasis, graphics::VertexFormatNumber(VertexFormat::Byte4Snorm),
          vertices * SkinnedLodTestTangentBytes);
    lod.texCoords.Clear();
    MeshRenderStream uv;
    place(uv, graphics::VertexFormatNumber(VertexFormat::Half2), vertices * SkinnedLodTestUvBytes);
    if (!lod.texCoords.TryPushBack(uv)) {
        return false;
    }

    lod.colors = MeshRenderStream{};
    const bool wideBones = shape.boneMapSize > MeshBoneIndex8Limit;
    const usize boneBytes = wideBones ? sizeof(uint16) : sizeof(uint8);
    const usize weightBytes = shape.wideWeights ? sizeof(uint16) : sizeof(uint8);
    const uint64 slots = vertices * shape.influences;
    place(lod.boneIndices,
          graphics::VertexFormatNumber(wideBones ? VertexFormat::UShort4 : VertexFormat::UByte4),
          slots * boneBytes);
    place(lod.boneWeights,
          graphics::VertexFormatNumber(shape.wideWeights ? VertexFormat::UShort4Unorm
                                                         : VertexFormat::UByte4Unorm),
          slots * weightBytes);
    lod.skinWeightProfiles.Clear();
    lod.morphTargets.Clear();
    const graphics::IndexFormat indexFormat =
        shape.wideIndices ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16;
    const usize indexBytes = shape.wideIndices ? sizeof(uint32) : sizeof(uint16);
    lod.indexFormat = graphics::IndexFormatNumber(indexFormat);
    offset = SkinnedLodTestAlign(offset);
    lod.indices.vertexFormat = MeshRenderStreamNone;
    lod.indices.offset = offset;
    lod.indices.byteSize = SkinnedLodTestIndexCount * indexBytes;
    offset += lod.indices.byteSize;
    lod.data.bulkId = 1;
    lod.data.rawBytes = offset;
    lod.sections.Clear();
    for (usize at = 0; at < SkinnedLodTestTriangleCount; ++at) {
        const usize triangle = SkinnedLodTestSectionTriangle(shape, at);
        const uint32* corners = SkinnedLodTestTriangles + triangle * SkinnedLodTestCorners;
        MeshRenderSection section;
        section.materialIndex = SkinnedLodTestMaterials[at];
        section.firstIndex = static_cast<uint32>(triangle * SkinnedLodTestCorners);
        section.triangleCount = 1;
        section.minVertex = math::Min(corners[0], math::Min(corners[1], corners[2]));
        section.maxVertex = math::Max(corners[0], math::Max(corners[1], corners[2]));
        if (!lod.sections.TryPushBack(section)) {
            return false;
        }
    }

    lod.boneMap.Clear();
    for (usize slot = 0; slot < shape.boneMapSize; ++slot) {
        if (!lod.boneMap.TryPushBack(static_cast<uint16>(shape.boneMapBase + slot))) {
            return false;
        }
    }

    lod.requiredBones.Clear();
    if (!lod.requiredBones.TryPushBack(0) || !bytes.TryResize(static_cast<usize>(offset))) {
        return false;
    }

    platform::MemorySet(bytes.Data(), 0, bytes.Size());
    for (uint32 vertex = 0; vertex < SkinnedLodTestVertices; ++vertex) {
        for (uint32 axis = 0; axis < SkinnedLodTestAxes; ++axis) {
            StoreLittleEndian<uint32>(
                bytes.Data() + lod.positions.offset +
                    (vertex * SkinnedLodTestAxes + axis) * sizeof(float),
                platform::BitCast<uint32>(SkinnedLodTestPosition(vertex, axis)));
        }

        const usize first = static_cast<usize>(vertex) * shape.influences;
        const auto high = static_cast<uint16>(shape.boneMapSize - 1);
        // 칸 0만 마지막 bone map 칸이고 나머지 번호는 0이다(0으로 채웠다).
        if (wideBones) {
            StoreLittleEndian<uint16>(bytes.Data() + lod.boneIndices.offset + first * boneBytes,
                                      high);
        } else {
            bytes[lod.boneIndices.offset + first] = static_cast<uint8>(high);
        }

        if (shape.wideWeights) {
            uint8* weights = bytes.Data() + lod.boneWeights.offset + first * weightBytes;
            StoreLittleEndian<uint16>(weights, SkinnedLodTestHeavy16);
            StoreLittleEndian<uint16>(weights + weightBytes, SkinnedLodTestLight16);
        } else {
            bytes[lod.boneWeights.offset + first] = static_cast<uint8>(SkinnedLodTestHeavy8);
            bytes[lod.boneWeights.offset + first + 1] = static_cast<uint8>(SkinnedLodTestLight8);
        }
    }

    for (usize at = 0; at < SkinnedLodTestIndexCount; ++at) {
        uint8* target = bytes.Data() + lod.indices.offset + at * indexBytes;
        if (shape.wideIndices) {
            StoreLittleEndian<uint32>(target, SkinnedLodTestTriangles[at]);
        } else {
            StoreLittleEndian<uint16>(target, static_cast<uint16>(SkinnedLodTestTriangles[at]));
        }
    }

    return true;
}

} // namespace rocks::mesh_test
