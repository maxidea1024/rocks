#include "ClothSolverInternal.h"

#include <Cloth/ClothMath.h>
#include <Mesh/SkeletalMesh/Clothing/ClothMassMode.h>
#include <Mesh/SkeletalMesh/Clothing/ClothVertexBones.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::cloth_solver {

namespace {

// UE KinematicDistanceThreshold(ChaosClothingSimulationCloth.cpp:296)다. MaxDistance가 이보다 작은
// 정점이 고정 입자다.
constexpr float ClothKinematicDistanceThreshold = 0.1f;
// UE ClothingSimulationSolverConstant::WorldScale(1 m = 100 cm)다. 밀도 kg/m² → kg/cm²에 쓴다.
constexpr float ClothWorldScale = 100.0f;
// UE MinPerParticleMassClampMin(UE_SMALL_NUMBER)이다.
constexpr float ClothMinPerParticleMassClampMin = 1.0e-8f;
// 질량을 정하는 동안 invM 칸에 두는 쓰인 정점 표시다(끝에서 역질량으로 덮는다).
constexpr float ClothUsedVertexMark = 1.0f;

} // namespace

const Array<float>* FindWeightMap(const ClothSimMesh& mesh, ClothWeightTarget target,
                                  usize vertexCount) noexcept {
    for (const ClothTargetWeights& weights : mesh.weightMaps) {
        if (weights.target == target) {
            return weights.values.Size() == vertexCount ? &weights.values : nullptr;
        }
    }

    return nullptr;
}

Result<void> BuildSimTriangles(const ClothSimMesh& mesh, Array<uint32>& out) noexcept {
    if (auto appended = out.TryAppend(mesh.indices.View()); !appended) {
        return appended;
    }

    constexpr usize CornerCount = 3;
    const usize triangleCount = out.Size() / CornerCount;
    for (usize i = triangleCount; i > 0; --i) {
        const usize first = (i - 1) * CornerCount;
        const uint32 a = out[first];
        const uint32 b = out[first + 1];
        const uint32 c = out[first + 2];
        if (a != b && b != c && a != c) {
            continue;
        }

        // UE RemoveAtSwap: 마지막 삼각형을 이 자리로 옮기고 끝을 줄인다.
        const usize last = out.Size() - CornerCount;
        out[first] = out[last];
        out[first + 1] = out[last + 1];
        out[first + 2] = out[last + 2];
        if (auto resized = out.TryResize(last); !resized) {
            return resized;
        }
    }

    return Result<void>::Success();
}

void SkinLod(const ClothingData& data, const ClothSimMesh& mesh, const ClothSolverFrame& frame,
             const Transform3f& componentToSolver, Span<Vec3> positions,
             Span<Vec3> normals) noexcept {
    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const ClothVertexBones& bones = mesh.boneData[vertex];
        const Vec3& referencePosition = mesh.positions[vertex];
        const Vec3& referenceNormal = mesh.normals[vertex];
        Vec3 position(0.0f, 0.0f, 0.0f);
        Vec3 normal(0.0f, 0.0f, 0.0f);
        // UE switch 낙하 순서대로 마지막 영향부터 더한다(12개 넘으면 12개만).
        const uint32 influenceCount = bones.influenceCount < ClothMaxBoneInfluences
                                          ? bones.influenceCount
                                          : ClothMaxBoneInfluences;
        for (uint32 k = influenceCount; k > 0; --k) {
            const usize meshBone =
                static_cast<usize>(data.usedBoneIndices[bones.boneIndices[k - 1]]);
            const Mat4& boneMatrix = frame.boneMatrices[meshBone];
            const float weight = bones.boneWeights[k - 1];
            position += boneMatrix.TransformPoint(referencePosition) * weight;
            normal += boneMatrix.TransformVector(referenceNormal) * weight;
        }

        // UE FTransform3f::TransformPosition·TransformVector처럼 회전을 다시 정규화하지
        // 않는다(float로 좁힌 회전은 길이가 정확히 1이 아니다 — 9.2.3절).
        const Quat& rotation = componentToSolver.rotation;
        positions[vertex] = rotation.RotateVector(position * componentToSolver.scale) +
                            componentToSolver.translation;
        normals[vertex] =
            cloth_math::GetSafeNormal(rotation.RotateVector(normal * componentToSolver.scale));
    }
}

void ResetStartPose(ClothSolverState& state, const ClothSolverLod& lod) noexcept {
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    for (uint32 i = lod.offset; i < lod.offset + lod.count; ++i) {
        const Vec3 position = state.animPositions[i];
        const Vec3 normal = state.animNormals[i];
        state.p[i] = position;
        state.x[i] = position;
        state.oldAnimPositions[i] = position;
        state.interpolatedAnimPositions[i] = position;
        state.oldAnimNormals[i] = normal;
        state.interpolatedAnimNormals[i] = normal;
        state.v[i] = zero;
        state.animVelocities[i] = zero;
    }
}

void SetLodMass(ClothSolverState& state, ClothSolverLod& lod, const ClothConfig& config,
                const ClothSimMesh& mesh) noexcept {
    const uint32 begin = lod.offset;
    const uint32 end = lod.offset + lod.count;
    // 쓰인 정점(sim 삼각형 목록에 나오는 정점 — UE Mesh.GetVertices())을 invM 칸에 표시한다.
    for (uint32 i = begin; i < end; ++i) {
        state.m[i] = 0.0f;
        state.invM[i] = 0.0f;
    }

    for (const uint32 vertex : lod.triangles) {
        state.invM[begin + vertex] = ClothUsedVertexMark;
    }

    if (config.massMode == ClothMassMode::UniformMass) {
        for (uint32 i = begin; i < end; ++i) {
            state.m[i] = state.invM[i] == ClothUsedVertexMark ? config.uniformMass : 0.0f;
        }
    } else {
        // 면적 비례(UE SetParticleMassPerArea): 시작 pose x의 삼각형 면적 1/3씩이다.
        float totalArea = 0.0f;
        for (usize t = 0; t + 2 < lod.triangles.Size(); t += 3) {
            const uint32 i0 = begin + lod.triangles[t];
            const uint32 i1 = begin + lod.triangles[t + 1];
            const uint32 i2 = begin + lod.triangles[t + 2];
            const float area =
                0.5f * Cross(state.x[i1] - state.x[i0], state.x[i2] - state.x[i0]).Length();
            totalArea += area;
            const float thirdArea = area / 3.0f;
            state.m[i0] += thirdArea;
            state.m[i1] += thirdArea;
            state.m[i2] += thirdArea;
        }

        float density = config.density / (ClothWorldScale * ClothWorldScale);
        if (config.massMode == ClothMassMode::TotalMass) {
            density = totalArea > 0.0f ? config.totalMass / totalArea : 1.0f;
        }

        for (uint32 i = begin; i < end; ++i) {
            if (state.invM[i] == ClothUsedVertexMark) {
                state.m[i] *= density;
            }
        }
    }

    const float minMass = config.minPerParticleMass > ClothMinPerParticleMassClampMin
                              ? config.minPerParticleMass
                              : ClothMinPerParticleMassClampMin;
    const Array<float>* maxDistances =
        FindWeightMap(mesh, ClothWeightTarget::MaxDistance, lod.count);
    uint32 kinematicCount = 0;
    for (uint32 i = begin; i < end; ++i) {
        state.m[i] = state.m[i] > minMass ? state.m[i] : minMass;
        const float maxDistance = maxDistances != nullptr ? (*maxDistances)[i - begin] : 0.0f;
        state.invM[i] = maxDistance < ClothKinematicDistanceThreshold ? 0.0f : 1.0f / state.m[i];
        if (state.invM[i] == 0.0f) {
            ++kinematicCount;
        }
    }

    lod.kinematicCount = kinematicCount;
}

void ComputeLodNormals(ClothSolverState& state, const ClothSolverLod& lod) noexcept {
    const uint32 begin = lod.offset;
    const uint32 end = lod.offset + lod.count;
    for (uint32 i = begin; i < end; ++i) {
        state.normals[i] = Vec3(0.0f, 0.0f, 0.0f);
    }

    // 정점마다 자기 삼각형 면 법선을 목록 순서로 더한다(UE PointToTriangleMap 순서와 같다).
    for (usize t = 0; t + 2 < lod.triangles.Size(); t += 3) {
        const uint32 i0 = begin + lod.triangles[t];
        const uint32 i1 = begin + lod.triangles[t + 1];
        const uint32 i2 = begin + lod.triangles[t + 2];
        const Vec3 p10 = state.x[i1] - state.x[i0];
        const Vec3 p20 = state.x[i2] - state.x[i0];
        const Vec3 faceNormal = cloth_math::GetSafeNormal(Cross(p20, p10));
        state.normals[i0] += faceNormal;
        state.normals[i1] += faceNormal;
        state.normals[i2] += faceNormal;
    }

    for (uint32 i = begin; i < end; ++i) {
        state.normals[i] = cloth_math::GetSafeNormal(state.normals[i]);
    }
}

} // namespace rocks::cloth_solver
