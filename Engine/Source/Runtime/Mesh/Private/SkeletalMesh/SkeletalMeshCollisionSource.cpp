// 스킨 메시 per-poly 충돌 원천 함수(Docs/Design/PhysicsModule 9.9.1절 PH9e2a).
#include <Mesh/SkeletalMesh/SkeletalMeshCollisionSource.h>

#include <Base/Endian.h>
#include <Base/NumericLimits.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 렌더 LOD 위치 원소(Float3)의 성분 수·byte 수다(SkinnedRenderLod 배치).
constexpr usize PerPolyPositionComponents = 3;
constexpr usize PerPolyPositionBytes = PerPolyPositionComponents * sizeof(float);
// 삼각형 하나의 index 수다.
constexpr usize PerPolyIndicesPerTriangle = 3;

usize PerPolyTriangleCount(const SkinnedRenderLod& lod) noexcept {
    usize count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

Result<void> ReadPerPolyPositions(const SkinnedRenderLod& lod, Span<const uint8> data,
                                  Array<Vec3d>& out) noexcept {
    if (auto reserved = out.TryReserve(lod.vertexCount); !reserved) {
        return reserved;
    }

    const uint8* positions = data.Data() + lod.positions.offset;
    for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        const uint8* at = positions + static_cast<usize>(vertex) * PerPolyPositionBytes;
        const auto x = platform::BitCast<float>(LoadLittleEndian<uint32>(at));
        const auto y = platform::BitCast<float>(LoadLittleEndian<uint32>(at + sizeof(float)));
        const auto z = platform::BitCast<float>(
            LoadLittleEndian<uint32>(at + (PerPolyPositionComponents - 1) * sizeof(float)));
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(
            Vec3d(static_cast<double>(x), static_cast<double>(y), static_cast<double>(z)));
    }

    return Result<void>::Success();
}

Result<void> ReadPerPolyTriangles(const SkinnedRenderLod& lod, Span<const uint8> data,
                                  SkeletalMeshPerPolySource& out) noexcept {
    const usize triangles = PerPolyTriangleCount(lod);
    if (auto reserved = out.indices.TryReserve(triangles * PerPolyIndicesPerTriangle); !reserved) {
        return reserved;
    }

    if (auto reserved = out.materialSlots.TryReserve(triangles); !reserved) {
        return reserved;
    }

    const bool wide =
        graphics::IndexFormatFromNumber(lod.indexFormat).Value() == graphics::IndexFormat::UInt32;
    const usize width = wide ? sizeof(uint32) : sizeof(uint16);
    const uint8* source = data.Data() + lod.indices.offset;
    const auto readIndex = [&](usize position) noexcept {
        const uint8* at = source + position * width;
        return wide ? LoadLittleEndian<uint32>(at) : uint32{LoadLittleEndian<uint16>(at)};
    };

    for (const MeshRenderSection& section : lod.sections) {
        if (section.materialIndex > NumericLimits<uint16>::Max()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const usize first =
                section.firstIndex + static_cast<usize>(triangle) * PerPolyIndicesPerTriangle;
            // 용량을 앞에서 잡았으므로 실패하지 않는다. v0·v1을 바꾼다(UE bFlipNormals).
            (void)out.materialSlots.TryPushBack(static_cast<uint16>(section.materialIndex));
            (void)out.indices.TryPushBack(readIndex(first + 1));
            (void)out.indices.TryPushBack(readIndex(first));
            (void)out.indices.TryPushBack(readIndex(first + 2));
        }
    }

    return Result<void>::Success();
}

Result<void> ReadPerPolyInfluences(const SkinnedRenderLod& lod, Span<const uint8> data,
                                   SkeletalMeshPerPolySource& out) noexcept {
    const usize count = static_cast<usize>(lod.vertexCount) * lod.influencesPerVertex;
    if (auto reserved = out.influenceBones.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = out.influenceWeights.TryReserve(count); !reserved) {
        return reserved;
    }

    const bool wideIndex = lod.boneIndices.vertexFormat ==
                           graphics::VertexFormatNumber(graphics::VertexFormat::UShort4);
    const bool wideWeight = lod.boneWeights.vertexFormat ==
                            graphics::VertexFormatNumber(graphics::VertexFormat::UShort4Unorm);
    const float total =
        static_cast<float>(wideWeight ? uint32{BoneWeightTotal} : uint32{SkinWeightTotal8});
    const uint8* indexBytes = data.Data() + lod.boneIndices.offset;
    const uint8* weightBytes = data.Data() + lod.boneWeights.offset;
    for (usize at = 0; at < count; ++at) {
        const uint32 slot =
            wideIndex ? LoadLittleEndian<uint16>(indexBytes + at * sizeof(uint16)) : indexBytes[at];
        const uint32 weight = wideWeight
                                  ? LoadLittleEndian<uint16>(weightBytes + at * sizeof(uint16))
                                  : weightBytes[at];
        // 빈 칸(가중치 0)은 번호 0이고 bone map이 비어 있을 수 있다 — 뼈 0으로 둔다.
        const uint16 bone =
            weight == 0 || slot >= lod.boneMap.Size() ? uint16{0} : lod.boneMap[slot];
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.influenceBones.TryPushBack(bone);
        (void)out.influenceWeights.TryPushBack(static_cast<float>(weight) / total);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ExtractSkeletalMeshPerPolySource(const SkinnedRenderLod& lod, Span<const uint8> data,
                                              SkeletalMeshPerPolySource& out) noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    out.materialSlots.Clear();
    out.influenceBones.Clear();
    out.influenceWeights.Clear();
    out.influencesPerVertex = lod.influencesPerVertex;
    if (data.IsEmpty() || lod.data.IsEmpty() || data.Size() != lod.data.rawBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto positions = ReadPerPolyPositions(lod, data, out.vertices); !positions) {
        return positions;
    }

    if (auto triangles = ReadPerPolyTriangles(lod, data, out); !triangles) {
        return triangles;
    }

    return ReadPerPolyInfluences(lod, data, out);
}

} // namespace rocks
