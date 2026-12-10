#pragma once

#include <Base/Endian.h>
#include <Core/Containers/Array.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Platform/Memory.h>

// 시험용 쿠킹 스킨 LOD 하나와 그 bulk byte다(Mesh·WorldIntegration 시험이 함께 쓴다 — per-poly 원천
// PhysicsModule 9.9.1절 PH9e2a). 정점 넷(위치 (v, 2v + 0.5, -3v)), 삼각형 둘 {0, 1, 2}·{2, 1, 3}을
// 섹션 둘(머티리얼 2·5)에 하나씩, 정점마다 영향 넷: 칸 0 = (마지막 bone map 칸, 큰 가중치), 칸 1 =
// (칸 0, 작은 가중치), 칸 2·3 = (칸 0, 가중치 0). bone map은 칸 s → 뼈 base + s다(엄격 증가).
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
};

inline constexpr uint32 SkinnedLodTestVertices = 4;
inline constexpr uint32 SkinnedLodTestInfluences = 4;
inline constexpr uint32 SkinnedLodTestTriangles[6] = {0, 1, 2, 2, 1, 3};
inline constexpr uint32 SkinnedLodTestMaterials[2] = {2, 5};
// 칸 0·1의 가중치다(8비트 합 255, 16비트 합 65535).
inline constexpr uint16 SkinnedLodTestHeavy8 = 200;
inline constexpr uint16 SkinnedLodTestLight8 = 55;
inline constexpr uint16 SkinnedLodTestHeavy16 = 60000;
inline constexpr uint16 SkinnedLodTestLight16 = 5535;

inline uint64 SkinnedLodTestAlign(uint64 value) noexcept {
    return (value + MeshRenderStreamAlignment - 1) & ~(MeshRenderStreamAlignment - 1);
}

inline float SkinnedLodTestPosition(uint32 vertex, uint32 axis) noexcept {
    const auto value = static_cast<float>(vertex);
    return axis == 0 ? value : axis == 1 ? 2.0f * value + 0.5f : -3.0f * value;
}

// lod를 채우고 bytes를 그 bulk(data.bulkId 1)로 만든다. 오류는 할당 실패뿐이다(false).
inline bool BuildSkinnedLodBytes(SkinnedRenderLod& lod, Array<uint8>& bytes,
                                 const SkinnedLodBytesShape& shape) noexcept {
    using graphics::VertexFormat;
    lod.vertexCount = SkinnedLodTestVertices;
    lod.influencesPerVertex = SkinnedLodTestInfluences;
    uint64 offset = 0;
    auto place = [&](MeshRenderStream& stream, uint32 format, uint64 size) noexcept {
        offset = SkinnedLodTestAlign(offset);
        stream.vertexFormat = format;
        stream.offset = offset;
        stream.byteSize = size;
        offset += size;
    };
    const uint64 vertices = SkinnedLodTestVertices;
    place(lod.positions, graphics::VertexFormatNumber(VertexFormat::Float3), vertices * 12);
    place(lod.tangentBasis, graphics::VertexFormatNumber(VertexFormat::Byte4Snorm), vertices * 8);
    lod.texCoords.Clear();
    MeshRenderStream uv;
    place(uv, graphics::VertexFormatNumber(VertexFormat::Half2), vertices * 4);
    if (!lod.texCoords.TryPushBack(uv)) {
        return false;
    }

    lod.colors = MeshRenderStream{};
    const bool wideBones = shape.boneMapSize > MeshBoneIndex8Limit;
    const usize boneBytes = wideBones ? sizeof(uint16) : sizeof(uint8);
    const usize weightBytes = shape.wideWeights ? sizeof(uint16) : sizeof(uint8);
    const uint64 slots = vertices * SkinnedLodTestInfluences;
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
    lod.indices.byteSize = sizeof(SkinnedLodTestTriangles) / sizeof(uint32) * indexBytes;
    offset += lod.indices.byteSize;
    lod.data.bulkId = 1;
    lod.data.rawBytes = offset;
    lod.sections.Clear();
    for (uint32 at = 0; at < 2; ++at) {
        MeshRenderSection section;
        section.materialIndex = SkinnedLodTestMaterials[at];
        section.firstIndex = at * 3;
        section.triangleCount = 1;
        section.minVertex = at;
        section.maxVertex = at + 2;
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
        for (uint32 axis = 0; axis < 3; ++axis) {
            StoreLittleEndian<uint32>(
                bytes.Data() + lod.positions.offset + (vertex * 3 + axis) * sizeof(float),
                platform::BitCast<uint32>(SkinnedLodTestPosition(vertex, axis)));
        }

        const usize first = static_cast<usize>(vertex) * SkinnedLodTestInfluences;
        const auto high = static_cast<uint16>(shape.boneMapSize - 1);
        // 칸 0만 마지막 bone map 칸이고 나머지 번호는 0이다(0으로 채웠다).
        if (wideBones) {
            StoreLittleEndian<uint16>(bytes.Data() + lod.boneIndices.offset + first * 2, high);
        } else {
            bytes[lod.boneIndices.offset + first] = static_cast<uint8>(high);
        }

        if (shape.wideWeights) {
            uint8* weights = bytes.Data() + lod.boneWeights.offset + first * 2;
            StoreLittleEndian<uint16>(weights, SkinnedLodTestHeavy16);
            StoreLittleEndian<uint16>(weights + 2, SkinnedLodTestLight16);
        } else {
            bytes[lod.boneWeights.offset + first] = static_cast<uint8>(SkinnedLodTestHeavy8);
            bytes[lod.boneWeights.offset + first + 1] = static_cast<uint8>(SkinnedLodTestLight8);
        }
    }

    for (usize at = 0; at < sizeof(SkinnedLodTestTriangles) / sizeof(uint32); ++at) {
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
