#pragma once

// 스킨 메시 렌더 LOD의 byte를 만드는 시험 도구다(SkinnedRenderLod.h의 배치 — 위치, 기저, UV, 색,
// 영향 번호, 가중치, index 차례). 정점 값을 읽는 코드(SkinnedMeshLodVertices, CPU skinning, 표본
// 쿠킹)의 시험이 원래 값과 견준다. 위치·기저·UV·색은 정적 도구(StaticMeshLodTestSupport.h)를 쓴다.
#include "StaticMeshLodTestSupport.h"

#include <Mesh/SkeletalMesh/SkeletalMeshRenderData.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>

namespace skinned_lod_test_support {

using namespace rocks;
using static_mesh_lod_test_support::LodLayout;
using static_mesh_lod_test_support::LodVertex;

inline constexpr uint32 MaxTestInfluences = MeshCookedInfluencesHigh;

// 정점 하나다. weights는 저장 값(8비트면 합 255, 16비트면 합 65535)이다.
struct SkinnedLodVertex {
    LodVertex base;
    uint16 bones[MaxTestInfluences] = {};
    uint16 weights[MaxTestInfluences] = {};
};

struct SkinnedLodLayout {
    LodLayout base;
    uint32 influences = MeshCookedInfluencesLow;
    bool wideWeights = false;
    // bone map 크기다(MeshBoneIndex8Limit보다 크면 영향 번호가 16비트). 값은 0, 1, 2, …다.
    usize boneMapSize = 2;
};

// vertices와 indices를 layout의 배치로 bytes에 쓰고 lod를 채운다(섹션 하나 — 모든 삼각형, 재질
// 0, requiredBones {0}). lod.data는 bulk 번호 1이고 크기는 bytes 전체다. 실패하면 false다.
inline bool WriteSkinnedLod(SkinnedRenderLod& lod, Array<uint8>& bytes,
                            Span<const SkinnedLodVertex> vertices, Span<const uint32> indices,
                            const SkinnedLodLayout& layout) noexcept {
    using graphics::VertexFormat;
    using static_mesh_lod_test_support::PlaceStream;
    using static_mesh_lod_test_support::StoreBasis;
    using static_mesh_lod_test_support::StoreFloat;
    constexpr usize PositionBytes = 3 * sizeof(float);
    const LodLayout& base = layout.base;
    bytes.Clear();
    lod.texCoords.Clear();
    lod.vertexCount = static_cast<uint32>(vertices.Size());
    lod.influencesPerVertex = layout.influences;
    uint8* start =
        PlaceStream(bytes, lod.positions, graphics::VertexFormatNumber(VertexFormat::Float3),
                    vertices.Size() * PositionBytes);
    if (start == nullptr) {
        return false;
    }

    for (const SkinnedLodVertex& vertex : vertices) {
        StoreFloat(start, vertex.base.position.x);
        StoreFloat(start + sizeof(float), vertex.base.position.y);
        StoreFloat(start + 2 * sizeof(float), vertex.base.position.z);
        start += PositionBytes;
    }

    const VertexFormat basis =
        base.wideTangents ? VertexFormat::Short4Snorm : VertexFormat::Byte4Snorm;
    const usize basisBytes = graphics::VertexFormatSize(basis);
    start = PlaceStream(bytes, lod.tangentBasis, graphics::VertexFormatNumber(basis),
                        vertices.Size() * basisBytes * 2);
    if (start == nullptr) {
        return false;
    }

    for (const SkinnedLodVertex& vertex : vertices) {
        StoreBasis(start, base.wideTangents, vertex.base.tangent, 1.0f);
        StoreBasis(start + basisBytes, base.wideTangents, vertex.base.normal,
                   vertex.base.binormalSign);
        start += basisBytes * 2;
    }

    // UV는 정적 도구가 LodVertex 목록으로 쓴다.
    Array<LodVertex> plain(bytes.GetAllocator());
    for (const SkinnedLodVertex& vertex : vertices) {
        if (!plain.TryPushBack(vertex.base)) {
            return false;
        }
    }

    if (!static_mesh_lod_test_support::WriteTexCoords(lod, bytes, plain.View(), base)) {
        return false;
    }

    lod.colors = MeshRenderStream{};
    if (base.colors) {
        const VertexFormat format =
            base.blueFirst ? VertexFormat::Bgra8Unorm : VertexFormat::UByte4Unorm;
        start = PlaceStream(bytes, lod.colors, graphics::VertexFormatNumber(format),
                            vertices.Size() * 4);
        if (start == nullptr) {
            return false;
        }

        for (const SkinnedLodVertex& vertex : vertices) {
            const Color& color = vertex.base.color;
            start[0] = base.blueFirst ? color.b : color.r;
            start[1] = color.g;
            start[2] = base.blueFirst ? color.r : color.b;
            start[3] = color.a;
            start += 4;
        }
    }

    const bool wideBones = layout.boneMapSize > MeshBoneIndex8Limit;
    const usize boneWidth = wideBones ? sizeof(uint16) : 1;
    start = PlaceStream(
        bytes, lod.boneIndices,
        graphics::VertexFormatNumber(wideBones ? VertexFormat::UShort4 : VertexFormat::UByte4),
        vertices.Size() * layout.influences * boneWidth);
    if (start == nullptr) {
        return false;
    }

    for (const SkinnedLodVertex& vertex : vertices) {
        for (uint32 slot = 0; slot < layout.influences; ++slot) {
            if (wideBones) {
                StoreLittleEndian<uint16>(start, vertex.bones[slot]);
            } else {
                start[0] = static_cast<uint8>(vertex.bones[slot]);
            }
            start += boneWidth;
        }
    }

    const usize weightWidth = layout.wideWeights ? sizeof(uint16) : 1;
    start =
        PlaceStream(bytes, lod.boneWeights,
                    graphics::VertexFormatNumber(layout.wideWeights ? VertexFormat::UShort4Unorm
                                                                    : VertexFormat::UByte4Unorm),
                    vertices.Size() * layout.influences * weightWidth);
    if (start == nullptr) {
        return false;
    }

    for (const SkinnedLodVertex& vertex : vertices) {
        for (uint32 slot = 0; slot < layout.influences; ++slot) {
            if (layout.wideWeights) {
                StoreLittleEndian<uint16>(start, vertex.weights[slot]);
            } else {
                start[0] = static_cast<uint8>(vertex.weights[slot]);
            }
            start += weightWidth;
        }
    }

    lod.indexFormat = graphics::IndexFormatNumber(base.wideIndices ? graphics::IndexFormat::UInt32
                                                                   : graphics::IndexFormat::UInt16);
    const usize width = base.wideIndices ? sizeof(uint32) : sizeof(uint16);
    start = PlaceStream(bytes, lod.indices, MeshRenderStreamNone, indices.Size() * width);
    if (start == nullptr) {
        return false;
    }

    for (const uint32 index : indices) {
        if (base.wideIndices) {
            StoreLittleEndian<uint32>(start, index);
        } else {
            StoreLittleEndian<uint16>(start, static_cast<uint16>(index));
        }
        start += width;
    }

    lod.data.bulkId = 1;
    lod.data.rawBytes = bytes.Size();
    lod.sections.Clear();
    MeshRenderSection section;
    section.triangleCount = static_cast<uint32>(indices.Size() / 3);
    section.maxVertex = vertices.IsEmpty() ? 0 : static_cast<uint32>(vertices.Size() - 1);
    lod.boneMap.Clear();
    lod.requiredBones.Clear();
    for (usize bone = 0; bone < layout.boneMapSize; ++bone) {
        if (!lod.boneMap.TryPushBack(static_cast<uint16>(bone))) {
            return false;
        }
    }

    return lod.sections.TryPushBack(section) && lod.requiredBones.TryPushBack(0);
}

} // namespace skinned_lod_test_support
