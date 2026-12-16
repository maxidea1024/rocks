#include <Cloth/ClothRenderDeform.h>

#include <Cloth/ClothMath.h>
#include <Core/Math/MathUtility.h>

// 천 결과를 렌더 정점에 얹는 CPU 참조다(Docs/Design/ClothSimulation 14.2절 — UE
// GpuSkinVertexFactory.ush ClothingPosition·SkinTangents·VertexFactoryGetInstanceSpacePosition).
namespace rocks {

namespace {

// 정적 비율 칸의 분모다(UE 1 − SourceMeshVertIndices.w / 65535 — skin만 표지 값과 같다).
constexpr double ClothRenderStaticRatioScale = static_cast<double>(ClothRenderMappingSkinOnly);
// 가중치 합 하한이다(UE ClothingPosition·SkinTangents의 SumWeights > 1e-4f).
constexpr double ClothRenderMinWeightSum = 1.0e-4;
// 삼각형 꼭짓점 번호 칸 수와 정적 비율 칸 번호다(ClothRenderMapping::sourceIndices).
constexpr usize ClothRenderCornerCount = 3;
constexpr usize ClothRenderRatioSlot = 3;

// 천 정점 영향인지다(UE IsSimulatedVertex — SimulIndices.w < 0xFFFF).
bool ClothRenderSimulated(const ClothRenderMapping& mapping) noexcept {
    return mapping.sourceIndices[ClothRenderRatioSlot] < ClothRenderMappingSkinOnly;
}

// 무게중심 (b0, b1, b2)와 법선 방향 거리로 천 삼각형 위 점을 만든다(UE A + NA × d × |s.x| …).
Vec3d ClothRenderOffsetPoint(const Vec3d (&corners)[ClothRenderCornerCount],
                             const Vec3d (&normals)[ClothRenderCornerCount], double b0, double b1,
                             double b2, double distance, const Vec3d& scale) noexcept {
    const Vec3d a = corners[0] + normals[0] * distance * scale.x;
    const Vec3d b = corners[1] + normals[1] * distance * scale.y;
    const Vec3d c = corners[2] + normals[2] * distance * scale.z;
    return a * b0 + b * b1 + c * b2;
}

// 정점 하나의 매핑 번호가 천 입자 범위 안인지다(쓰는 영향만 — 14.2절 오류).
bool ClothRenderIndicesInRange(const ClothRenderMapping* mappings, usize influenceCount,
                               usize simCount) noexcept {
    if (!ClothRenderSimulated(mappings[0])) {
        return true;
    }

    for (usize influence = 0; influence < influenceCount; ++influence) {
        const ClothRenderMapping& mapping = mappings[influence];
        if (!ClothRenderSimulated(mapping)) {
            continue;
        }

        for (usize corner = 0; corner < ClothRenderCornerCount; ++corner) {
            if (mapping.sourceIndices[corner] >= simCount) {
                return false;
            }
        }
    }

    return true;
}

// 정점 하나에 천 결과를 얹는다(입력 검사를 마친 뒤 — 14.2절 1–8).
ClothRenderVertex ClothRenderDeformVertex(const ClothRenderDeformInput& input,
                                          const Transform3d& clothToLocal,
                                          const ClothRenderMapping* mappings,
                                          const ClothRenderVertex& skinned,
                                          const Vec3d& scale) noexcept {
    if (!ClothRenderSimulated(mappings[0])) {
        return skinned;
    }

    const usize influenceCount = input.influenceCount;
    const bool multiple = influenceCount > ClothRenderInfluencesSingle;
    Vec3d position(0.0, 0.0, 0.0);
    Vec3d normalEnd(0.0, 0.0, 0.0);
    Vec3d tangentEnd(0.0, 0.0, 0.0);
    usize used = 0;
    double weightSum = 0.0;
    double simul = 0.0;
    for (usize influence = 0; influence < influenceCount; ++influence) {
        const ClothRenderMapping& mapping = mappings[influence];
        if (!ClothRenderSimulated(mapping)) {
            continue;
        }

        ++used;
        Vec3d corners[ClothRenderCornerCount];
        Vec3d normals[ClothRenderCornerCount];
        for (usize corner = 0; corner < ClothRenderCornerCount; ++corner) {
            corners[corner] =
                cloth_math::ToDouble(input.simPositions[mapping.sourceIndices[corner]]);
            normals[corner] = cloth_math::ToDouble(input.simNormals[mapping.sourceIndices[corner]]);
        }

        simul += 1.0 - static_cast<double>(mapping.sourceIndices[ClothRenderRatioSlot]) /
                           ClothRenderStaticRatioScale;
        double weight = 1.0;
        if (multiple) {
            weight = static_cast<double>(mapping.weight);
            weightSum += weight;
        } else {
            weightSum = 1.0;
        }

        // 위치의 셋째 무게중심은 1 − x − y이고, 법선·tangent 끝점은 저장한 z다(UE 그대로).
        const Vec4& at = mapping.positionBaryCoordsAndDist;
        const Vec4& normalAt = mapping.normalBaryCoordsAndDist;
        const Vec4& tangentAt = mapping.tangentBaryCoordsAndDist;
        const double atX = static_cast<double>(at.x);
        const double atY = static_cast<double>(at.y);
        position += ClothRenderOffsetPoint(corners, normals, atX, atY, 1.0 - atX - atY,
                                           static_cast<double>(at.w), scale) *
                    weight;
        normalEnd +=
            ClothRenderOffsetPoint(corners, normals, static_cast<double>(normalAt.x),
                                   static_cast<double>(normalAt.y), static_cast<double>(normalAt.z),
                                   static_cast<double>(normalAt.w), scale) *
            weight;
        tangentEnd += ClothRenderOffsetPoint(corners, normals, static_cast<double>(tangentAt.x),
                                             static_cast<double>(tangentAt.y),
                                             static_cast<double>(tangentAt.z),
                                             static_cast<double>(tangentAt.w), scale) *
                      weight;
    }

    // 고정 영향도 분모에 든다(UE SimulWeight /= ClothNumInfluencesPerVertex).
    if (multiple) {
        simul /= static_cast<double>(influenceCount);
    }

    // 영향 0 검사 뒤라 used는 늘 1 이상이지만 UE 조건(NumInfluences > 0)을 그대로 둔다.
    if (used == 0 || !(weightSum > ClothRenderMinWeightSum)) {
        return skinned;
    }

    const double inverseWeight = 1.0 / weightSum;
    position = position * inverseWeight;
    normalEnd = normalEnd * inverseWeight;
    tangentEnd = tangentEnd * inverseWeight;
    const double blend = static_cast<double>(input.blendWeight) * simul;
    // UE lerp(skin, ClothToLocal · P, ClothBlendWeight × SimulWeight)다.
    ClothRenderVertex result;
    const Vec3d local = clothToLocal.TransformPoint(position);
    result.position = skinned.position + (local - skinned.position) * blend;
    // 천 기저는 TransformVector(scale 포함) 뒤 다시 정규화하지 않는다(UE와 같음). 길이 0 벡터의
    // 정규화는 0 벡터다(GPU는 정해지지 않은 값 — 14.2절 7).
    const Vec3d clothX =
        clothToLocal.TransformVector((tangentEnd - position).NormalizedOr(Vec3d::Zero()));
    const Vec3d clothZ =
        clothToLocal.TransformVector((normalEnd - position).NormalizedOr(Vec3d::Zero()));
    const Vec3d clothY = Cross(clothZ, clothX) * static_cast<double>(skinned.basisSign);
    const double keep = 1.0 - blend;
    result.tangentX = clothX * blend + skinned.tangentX * keep;
    result.tangentY = clothY * blend + skinned.tangentY * keep;
    result.tangentZ = clothZ * blend + skinned.tangentZ * keep;
    result.basisSign = skinned.basisSign;
    return result;
}

} // namespace

Result<void> ApplyClothToRenderVertices(const ClothRenderDeformInput& input,
                                        Span<ClothRenderVertex> out) noexcept {
    const usize vertexCount = input.skinned.Size();
    const usize influenceCount = input.influenceCount;
    if ((influenceCount != ClothRenderInfluencesSingle &&
         influenceCount != ClothRenderInfluencesMultiple) ||
        input.mappings.Size() != vertexCount * influenceCount || out.Size() != vertexCount ||
        input.simNormals.Size() != input.simPositions.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 계산 전에 모두 검사해 실패하면 out이 그대로다(14.2절 오류).
    const usize simCount = input.simPositions.Size();
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        if (!ClothRenderIndicesInRange(&input.mappings[vertex * influenceCount], influenceCount,
                                       simCount)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // mirrored 컴포넌트도 절댓값이다(UE abs(WorldScale) — 법선이 이미 뒤집혀 있다).
    const Vec3d scale(math::Abs(input.worldScale.x), math::Abs(input.worldScale.y),
                      math::Abs(input.worldScale.z));
    // 정점마다 다시 만들지 않게 한 번 바꿔 둔다.
    const Transform3d clothToLocal = input.clothToLocal.ToTransform3d();
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        // out이 skinned와 같은 배열이어도 되게 값을 먼저 읽는다.
        const ClothRenderVertex skinned = input.skinned[vertex];
        out[vertex] = ClothRenderDeformVertex(
            input, clothToLocal, &input.mappings[vertex * influenceCount], skinned, scale);
    }

    return Result<void>::Success();
}

} // namespace rocks
