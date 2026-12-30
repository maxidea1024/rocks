#include <AnimationRuntime/SkinVertexCpu.h>

#include <Core/Assert.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>

// 스킨 정점 CPU skinning이다(Docs/Design/Plume/09-DataPorts/09.21.7-Pu8g4Foundation.ko.md).
namespace rocks {

namespace {

// 행 벡터 점 변환이다(성분 i = dot((p, 1), columns[i])).
Vec3 TransformSkinPoint(const SkinningMatrix& matrix, const Vec3& point) noexcept {
    const auto component = [&](int index) noexcept {
        const float* column = matrix.columns[index];
        return point.x * column[0] + point.y * column[1] + point.z * column[2] + column[3];
    };
    return Vec3(component(0), component(1), component(2));
}

// 행 벡터 방향 변환이다(평행 이동 없음).
Vec3 TransformSkinVector(const SkinningMatrix& matrix, const Vec3& vector) noexcept {
    const auto component = [&](int index) noexcept {
        const float* column = matrix.columns[index];
        return vector.x * column[0] + vector.y * column[1] + vector.z * column[2];
    };
    return Vec3(component(0), component(1), component(2));
}

} // namespace

Vec3 SkinVertexPositionCpu(const SkinnedMeshLodVertices& lod, uint32 vertex,
                           Span<const SkinningMatrix> matrices) noexcept {
    ROCKS_ASSERT(matrices.Size() == lod.BoneMap().Size());
    ROCKS_ASSERT(vertex < lod.VertexCount());
    const Vec3 position = lod.Position(vertex);
    Vec3 out(0.0f, 0.0f, 0.0f);
    for (uint32 slot = 0; slot < lod.InfluenceSlots(); ++slot) {
        const SkinInfluence influence = lod.Influence(vertex, slot);
        if (!(influence.weight > 0.0f)) {
            continue;
        }

        out += TransformSkinPoint(matrices[influence.boneMapIndex], position) * influence.weight;
    }

    return out;
}

void SkinVertexBasisCpu(const SkinnedMeshLodVertices& lod, uint32 vertex,
                        Span<const SkinningMatrix> matrices, Vec3& outX, Vec3& outY,
                        Vec3& outZ) noexcept {
    ROCKS_ASSERT(matrices.Size() == lod.BoneMap().Size());
    ROCKS_ASSERT(vertex < lod.VertexCount());
    const Vec3 tangentX = lod.Tangent(vertex);
    const Vec3 tangentZ = lod.Normal(vertex);
    const Vec3 tangentY = Cross(tangentZ, tangentX) * lod.BinormalSign(vertex);
    outX = Vec3(0.0f, 0.0f, 0.0f);
    outY = Vec3(0.0f, 0.0f, 0.0f);
    outZ = Vec3(0.0f, 0.0f, 0.0f);
    for (uint32 slot = 0; slot < lod.InfluenceSlots(); ++slot) {
        const SkinInfluence influence = lod.Influence(vertex, slot);
        if (!(influence.weight > 0.0f)) {
            continue;
        }

        const SkinningMatrix& matrix = matrices[influence.boneMapIndex];
        outX += TransformSkinVector(matrix, tangentX) * influence.weight;
        outY += TransformSkinVector(matrix, tangentY) * influence.weight;
        outZ += TransformSkinVector(matrix, tangentZ) * influence.weight;
    }
}

} // namespace rocks
