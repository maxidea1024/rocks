#include "ClothSolverInternal.h"

#include <Cloth/ClothMath.h>
#include <Core/Assert.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>

// LOD 전환 얹기다(Docs/Design/ClothSimulation 10.5절 — UE FClothingSimulationMesh::WrapDeformLOD의
// 입자판·메시판).
namespace rocks::cloth_solver {

namespace {

// 10.5.2절 식: ((((A_a × X + B_a × W) + A_b × Y) + B_b × W) + A_c × Z) + B_c × W다(float,
// 왼쪽부터).
Vec3 ClothWrapPoint(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& normalA,
                    const Vec3& normalB, const Vec3& normalC, const Vec4& weights) noexcept {
    return a * weights.x + normalA * weights.w + b * weights.y + normalB * weights.w +
           c * weights.z + normalC * weights.w;
}

// 무게중심 보간 (A_a × X + A_b × Y) + A_c × Z다.
Vec3 ClothWrapBlend(const Vec3& a, const Vec3& b, const Vec3& c, const Vec4& weights) noexcept {
    return a * weights.x + b * weights.y + c * weights.z;
}

} // namespace

bool WrapClothLod(ClothSolverState& state, const ClothSolverCloth& cloth, int32 previous,
                  int32 current) noexcept {
    // 10.5.1절: 둘 다 LOD이고 한 단계 차이이며 전환 자료 길이 = 새 LOD 정점 수여야 한다.
    if (previous == ClothNoLod || current == ClothNoLod) {
        return false;
    }

    const int32 passed = previous < current ? current - previous : previous - current;
    if (passed != 1) {
        return false;
    }

    const ClothingLod& data = cloth.data->lods[static_cast<usize>(current)];
    const Array<ClothRenderMapping>& skin =
        previous < current ? data.transitionUpSkinData : data.transitionDownSkinData;
    const ClothSolverLod& from = cloth.lods[static_cast<usize>(previous)];
    const ClothSolverLod& to = cloth.lods[static_cast<usize>(current)];
    if (skin.Size() != to.count) {
        return false;
    }

    for (uint32 j = 0; j < to.count; ++j) {
        const ClothRenderMapping& mapping = skin[j];
        // 원천 번호는 Mesh 검사(ValidateClothTransition — 10.5.5절)가 모든 항목에서 본다. flag
        // 칸(sourceIndices[3])은 보지 않는다(UE와 같다).
        ROCKS_ASSERT(mapping.sourceIndices[0] < from.count &&
                     mapping.sourceIndices[1] < from.count &&
                     mapping.sourceIndices[2] < from.count);
        const uint32 a = from.offset + mapping.sourceIndices[0];
        const uint32 b = from.offset + mapping.sourceIndices[1];
        const uint32 c = from.offset + mapping.sourceIndices[2];
        const Vec4& weights = mapping.positionBaryCoordsAndDist;
        const uint32 target = to.offset + j;
        // 10.5.3절: 지난 skin(맞바꾸기 뒤라 L 구간의 old가 L의 지난 skin이다).
        state.oldAnimPositions[target] = ClothWrapPoint(
            state.oldAnimPositions[a], state.oldAnimPositions[b], state.oldAnimPositions[c],
            state.oldAnimNormals[a], state.oldAnimNormals[b], state.oldAnimNormals[c], weights);
        state.oldAnimNormals[target] = cloth_math::GetSafeNormal(ClothWrapBlend(
            state.oldAnimNormals[a], state.oldAnimNormals[b], state.oldAnimNormals[c], weights));
        // 10.5.2절: 입자(P는 L의 p, N은 L의 solver 법선, V는 L의 v).
        const Vec3 position = ClothWrapPoint(state.p[a], state.p[b], state.p[c], state.normals[a],
                                             state.normals[b], state.normals[c], weights);
        state.p[target] = position;
        state.x[target] = position;
        state.v[target] = ClothWrapBlend(state.v[a], state.v[b], state.v[c], weights);
    }

    return true;
}

} // namespace rocks::cloth_solver
