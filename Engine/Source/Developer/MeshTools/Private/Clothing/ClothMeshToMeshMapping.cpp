#include <MeshTools/Clothing/ClothMeshToMeshMapping.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <Cloth/ClothMath.h>
#include "ClothBarycentric.h"
#include "ClothTriangleGrid.h"
#include <Cloth/ClothUeAlgo.h>

namespace rocks {

namespace {

// 원천 정점 번호가 uint16 칸에 들어가는 최대 정점 수다(번호 0..0xFFFF).
constexpr usize ClothMappingMaxSourceVertices = 0x10000;

// 고정 정점 문턱이다(UE FPointWeightMap::IsBelowThreshold 기본 0.1).
constexpr float ClothMappingStaticThreshold = 0.1f;

// 칸 없음 표시다(UE INDEX_NONE).
constexpr int32 ClothMappingNoTriangle = -1;

// (삼각형 첫 index 위치, float 거리)다(UE TPair<int32, float> TriangleDistance).
struct ClothMappingNearTriangle {
    int32 baseIndex = ClothMappingNoTriangle;
    float distance = 0.0f;
};

// UE Kernel: (1 − R²)³, R = clamp(거리 / 반경, 0, 1), 반경 0이면 0.
float ClothMappingKernel(float distance, float maxDistance) noexcept {
    if (maxDistance == 0.0f) {
        return 0.0f;
    }

    // UE FMath::Max(0, FMath::Min(1, ratio)) — Min(A, B) = A < B ? A : B, Max(A, B) = B < A ? A : B
    // (GenericPlatformMath.h).
    const float ratio = distance / maxDistance;
    const float upper = 1.0f < ratio ? 1.0f : ratio;
    const float clamped = upper < 0.0f ? 0.0f : upper;
    const float oneMinusR2 = 1.0f - clamped * clamped;
    return oneMinusR2 * oneMinusR2 * oneMinusR2;
}

// 대상 정점 하나의 입력 값이다.
struct ClothMappingVertex {
    Vec3 position;
    Vec3 normal;
    Vec3 tangent;
};

// 원천 메시 준비 값이다.
struct ClothMappingSource {
    Span<const Vec3> positions;
    Span<const uint32> indices;
    Span<const Vec3> normals;
};

ClothMappingVertex ClothMappingTargetVertex(const ClothMappingInput& input, usize vertex) noexcept {
    ClothMappingVertex result;
    result.position = input.targetPositions[vertex];
    result.normal = input.targetNormals[vertex];
    result.tangent = input.targetTangents.IsEmpty() ? cloth_math::FindBestAxis(result.normal)
                                                    : input.targetTangents[vertex];
    return result;
}

// UE ClothMeshDesc::DistanceToTriangle: double 최근접점 거리를 float로.
float ClothMappingDistanceToTriangle(const ClothMappingSource& source, const Vec3d& position,
                                     usize baseIndex) noexcept {
    const Vec3d a = cloth_math::ToDouble(source.positions[source.indices[baseIndex]]);
    const Vec3d b = cloth_math::ToDouble(source.positions[source.indices[baseIndex + 1]]);
    const Vec3d c = cloth_math::ToDouble(source.positions[source.indices[baseIndex + 2]]);
    const Vec3d onTriangle = cloth_math::ClosestPointOnTriangleToPoint(position, a, b, c);
    return static_cast<float>(cloth_math::Size(cloth_math::Sub(onTriangle, position)));
}

// UE SingleSkinningDataForVertex: 퇴화 삼각형이면 out을 건드리지 않고 거짓.
bool ClothMappingSingle(const ClothMappingVertex& vertex, const ClothMappingSource& source,
                        usize baseIndex, ClothRenderMapping& out) noexcept {
    const uint32 indexA = source.indices[baseIndex];
    const uint32 indexB = source.indices[baseIndex + 1];
    const uint32 indexC = source.indices[baseIndex + 2];
    const Vec3& a = source.positions[indexA];
    const Vec3& b = source.positions[indexB];
    const Vec3& c = source.positions[indexC];
    const Vec3 triNormal = Cross(cloth_math::Sub(b, a), cloth_math::Sub(c, a));
    if (cloth_math::SizeSquared(triNormal) < cloth_math::SmallNumber) {
        return false;
    }

    const Vec3& na = source.normals[indexA];
    const Vec3& nb = source.normals[indexB];
    const Vec3& nc = source.normals[indexC];
    out.positionBaryCoordsAndDist =
        ClothBaryAndDistWithNormals(a, b, c, na, nb, nc, vertex.position);
    out.normalBaryCoordsAndDist = ClothBaryAndDistWithNormals(
        a, b, c, na, nb, nc, cloth_math::Add(vertex.position, vertex.normal));
    out.tangentBaryCoordsAndDist = ClothBaryAndDistWithNormals(
        a, b, c, na, nb, nc, cloth_math::Add(vertex.position, vertex.tangent));
    out.sourceIndices[0] = static_cast<uint16>(indexA);
    out.sourceIndices[1] = static_cast<uint16>(indexB);
    out.sourceIndices[2] = static_cast<uint16>(indexC);
    out.sourceIndices[3] = 0;
    out.weight = 1.0f;
    return true;
}

// UE FindCandidateTriangles(InTolerance = KINDA_SMALL_NUMBER): 삼각형이 100개를 넘을 때만 후보를
// 만든다. 상자 겹침 원소는 격자가 번호 오름차순으로 준다(UE BVH 원소와 같은 집합 — CXD16·8.12절).
Result<void> ClothMappingCandidates(const ClothMappingSource& source, ClothTriangleGrid& grid,
                                    const Vec3d& point, Array<int32>& candidates) noexcept {
    candidates.Clear();
    if (source.indices.Size() / 3 <= ClothBvhTriangleThreshold) {
        return Result<void>::Success();
    }

    const double tolerance = static_cast<double>(cloth_math::KindaSmallNumber);
    Vec3d boxMin(point.x - tolerance, point.y - tolerance, point.z - tolerance);
    Vec3d boxMax(point.x + tolerance, point.y + tolerance, point.z + tolerance);
    if (auto gathered = grid.GatherOverlaps(boxMin, boxMax, candidates); !gathered) {
        return gathered;
    }

    if (candidates.IsEmpty()) {
        return Result<void>::Success();
    }

    float closest = NumericLimits<float>::Max();
    for (const int32 triangle : candidates) {
        const float distance =
            ClothMappingDistanceToTriangle(source, point, static_cast<usize>(triangle) * 3);
        closest = distance < closest ? distance : closest;
    }

    // Chaos Thicken은 앞 상자를 다시 키운다(반 크기 1e-4 + d).
    const double grow = static_cast<double>(closest);
    boxMin = Vec3d(boxMin.x - grow, boxMin.y - grow, boxMin.z - grow);
    boxMax = Vec3d(boxMax.x + grow, boxMax.y + grow, boxMax.z + grow);
    return grid.GatherOverlaps(boxMin, boxMax, candidates);
}

// UE GetNBestTrianglesBaseIndices<5>: 칸 순서는 최대 heap 배치 그대로다.
Result<void> ClothMappingNearestTriangles(
    const ClothMappingSource& source, ClothTriangleGrid& grid, const Vec3d& point,
    Array<int32>& candidates,
    ClothMappingNearTriangle (&nearest)[ClothMappingMultipleInfluences]) noexcept {
    if (auto gathered = ClothMappingCandidates(source, grid, point, candidates); !gathered) {
        return gathered;
    }

    const usize influenceCount = ClothMappingMultipleInfluences;
    const usize triangleCount = source.indices.Size() / 3;
    const bool useCandidates = candidates.Size() >= influenceCount;
    const usize considered = useCandidates ? candidates.Size() : triangleCount;
    if (considered < influenceCount) {
        usize slot = 0;
        for (; slot < considered; ++slot) {
            const usize baseIndex = slot * 3;
            nearest[slot].baseIndex = static_cast<int32>(baseIndex);
            nearest[slot].distance = ClothMappingDistanceToTriangle(source, point, baseIndex);
        }

        for (; slot < influenceCount; ++slot) {
            nearest[slot].baseIndex = ClothMappingNoTriangle;
            nearest[slot].distance = 0.0f;
        }

        return Result<void>::Success();
    }

    const auto farther = [](const ClothMappingNearTriangle& left,
                            const ClothMappingNearTriangle& right) noexcept {
        return left.distance > right.distance;
    };
    const auto triangleAt = [&](usize position) noexcept {
        return useCandidates ? static_cast<usize>(candidates[position]) : position;
    };

    usize position = 0;
    for (; position < influenceCount; ++position) {
        const usize baseIndex = triangleAt(position) * 3;
        nearest[position].baseIndex = static_cast<int32>(baseIndex);
        nearest[position].distance = ClothMappingDistanceToTriangle(source, point, baseIndex);
    }

    cloth_ue_algo::Heapify(nearest, influenceCount, farther);
    for (; position < considered; ++position) {
        if (!useCandidates) {
            // 전수 갈래는 heap을 바꿀 수 없는(거리 ≥ root) 삼각형을 건너뛴다. 순서·비교·Heapify는
            // 그대로라 결과가 같다(8.12절 CX2c2).
            position = grid.NextPossiblyCloser(point, position, nearest[0].distance);
            if (position >= considered) {
                break;
            }
        }

        const usize baseIndex = triangleAt(position) * 3;
        const float distance = ClothMappingDistanceToTriangle(source, point, baseIndex);
        if (distance < nearest[0].distance) {
            nearest[0].baseIndex = static_cast<int32>(baseIndex);
            nearest[0].distance = distance;
            cloth_ue_algo::Heapify(nearest, influenceCount, farther);
        }
    }

    return Result<void>::Success();
}

// UE FMeshToMeshVertData 기본 생성 값(세 Vec4는 (0, 0, 0, 1), 앞 세 번호는 Rocks가 0으로 정한다).
ClothRenderMapping ClothMappingDefaultEntry() noexcept {
    ClothRenderMapping entry;
    const Vec4 unitW(0.0f, 0.0f, 0.0f, 1.0f);
    entry.positionBaryCoordsAndDist = unitW;
    entry.normalBaryCoordsAndDist = unitW;
    entry.tangentBaryCoordsAndDist = unitW;
    return entry;
}

// UE MultipleSkinningDataForVertex: 퇴화 삼각형이면 InvalidArgument(CXD15).
Result<void> ClothMappingMultiple(const ClothMappingVertex& vertex,
                                  const ClothMappingSource& source, ClothTriangleGrid& grid,
                                  float kernelRadius, Array<int32>& candidates,
                                  Span<ClothRenderMapping> slots) noexcept {
    ClothMappingNearTriangle nearest[ClothMappingMultipleInfluences];
    if (auto found = ClothMappingNearestTriangles(
            source, grid, cloth_math::ToDouble(vertex.position), candidates, nearest);
        !found) {
        return found;
    }

    float sumWeight = 0.0f;
    for (usize slot = 0; slot < ClothMappingMultipleInfluences; ++slot) {
        ClothRenderMapping& current = slots[slot];
        current = ClothMappingDefaultEntry();
        if (nearest[slot].baseIndex == ClothMappingNoTriangle) {
            current.weight = 0.0f;
            current.sourceIndices[3] = ClothRenderMappingSkinOnly;
            continue;
        }

        if (!ClothMappingSingle(vertex, source, static_cast<usize>(nearest[slot].baseIndex),
                                current)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        current.weight = ClothMappingKernel(nearest[slot].distance, kernelRadius);
        sumWeight += current.weight;
    }

    if (sumWeight > 0.0f) {
        for (usize slot = 0; slot < ClothMappingMultipleInfluences; ++slot) {
            slots[slot].weight /= sumWeight;
        }
    }

    return Result<void>::Success();
}

// UE FixZeroWeightVertices: 가중 합이 1e-4 미만인 정점을 영향 하나로 되돌린다. 퇴화면 칸 0을 그대로
// 두고 참을 돌려준다(Warning).
bool ClothMappingFixZeroWeights(const ClothMappingInput& input, const ClothMappingSource& source,
                                ClothTriangleGrid& grid,
                                Span<ClothRenderMapping> mappings) noexcept {
    bool degenerate = false;
    const usize vertexCount = input.targetPositions.Size();
    for (usize vertex = 0; vertex < vertexCount; ++vertex) {
        const usize first = vertex * ClothMappingMultipleInfluences;
        float sumWeight = 0.0f;
        for (usize slot = 0; slot < ClothMappingMultipleInfluences; ++slot) {
            const ClothRenderMapping& data = mappings[first + slot];
            if (data.sourceIndices[3] < ClothRenderMappingSkinOnly) {
                sumWeight += data.weight;
            }
        }

        if (!(sumWeight < ClothZeroWeightThreshold)) {
            continue;
        }

        const ClothMappingVertex target = ClothMappingTargetVertex(input, vertex);
        ClothRenderMapping& firstData = mappings[first];
        const usize closest = grid.ClosestTriangle(cloth_math::ToDouble(target.position));
        const uint16 previousFlag = firstData.sourceIndices[3];
        if (!ClothMappingSingle(target, source, closest, firstData)) {
            degenerate = true;
        }

        firstData.sourceIndices[3] = previousFlag;
        for (usize slot = 1; slot < ClothMappingMultipleInfluences; ++slot) {
            mappings[first + slot].sourceIndices[3] = ClothRenderMappingSkinOnly;
            mappings[first + slot].weight = 0.0f;
        }
    }

    return degenerate;
}

// UE PointWeightMap::IsBelowThreshold(0.1): 번호가 범위 안이고 값 ≤ 0.1.
bool ClothMappingIsStatic(Span<const float> maxDistances, uint16 index) noexcept {
    return index < maxDistances.Size() && maxDistances[index] <= ClothMappingStaticThreshold;
}

// UE ComputeVertexContributions: 넷째 칸(천 ↔ skin 비율)을 정한다.
void ClothMappingContributions(const ClothMappingInput& input,
                               Span<ClothRenderMapping> mappings) noexcept {
    if (input.maxDistances.IsEmpty()) {
        for (ClothRenderMapping& data : mappings) {
            data.sourceIndices[3] = 0;
        }

        return;
    }

    for (ClothRenderMapping& data : mappings) {
        const bool static0 = ClothMappingIsStatic(input.maxDistances, data.sourceIndices[0]);
        const bool static1 = ClothMappingIsStatic(input.maxDistances, data.sourceIndices[1]);
        const bool static2 = ClothMappingIsStatic(input.maxDistances, data.sourceIndices[2]);
        if ((static0 && static1 && static2) || (input.multipleInfluences && data.weight == 0.0f)) {
            data.sourceIndices[3] = ClothRenderMappingSkinOnly;
        } else if ((!static0 && !static1 && !static2) || !input.smoothTransition) {
            data.sourceIndices[3] = 0;
        } else {
            float staticAlpha = static_cast<float>(static0) * data.positionBaryCoordsAndDist.x +
                                static_cast<float>(static1) * data.positionBaryCoordsAndDist.y +
                                static_cast<float>(static2) * data.positionBaryCoordsAndDist.z;
            staticAlpha = staticAlpha < 0.0f ? 0.0f : (staticAlpha < 1.0f ? staticAlpha : 1.0f);
            data.sourceIndices[3] =
                static_cast<uint16>(staticAlpha * static_cast<float>(ClothRenderMappingSkinOnly));
        }
    }
}

// UE ComputeAveragedNormals(float).
Result<void> ClothMappingAveragedNormals(Span<const Vec3> positions, Span<const uint32> indices,
                                         Array<Vec3>& normals) noexcept {
    if (auto resized = normals.TryResize(positions.Size()); !resized) {
        return resized;
    }

    for (Vec3& normal : normals) {
        normal = Vec3(0.0f, 0.0f, 0.0f);
    }

    const usize triangleCount = indices.Size() / 3;
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const uint32 index0 = indices[triangle * 3];
        const uint32 index1 = indices[triangle * 3 + 1];
        const uint32 index2 = indices[triangle * 3 + 2];
        const Vec3& position0 = positions[index0];
        Vec3 normal = Cross(cloth_math::Sub(positions[index2], position0),
                            cloth_math::Sub(positions[index1], position0));
        if (cloth_math::Normalize(normal)) {
            normals[index0] = cloth_math::Add(normals[index0], normal);
            normals[index1] = cloth_math::Add(normals[index1], normal);
            normals[index2] = cloth_math::Add(normals[index2], normal);
        }
    }

    for (Vec3& normal : normals) {
        if (!cloth_math::Normalize(normal)) {
            normal = Vec3(1.0f, 0.0f, 0.0f);
        }
    }

    return Result<void>::Success();
}

// 성분이 모두 유한한지다(UE는 최근접 삼각형을 못 찾으면 check로 멈춘다 — 입구에서 거부한다).
bool ClothMappingFinite(Span<const Vec3> values) noexcept {
    for (const Vec3& value : values) {
        if (!math::IsFinite(value.x) || !math::IsFinite(value.y) || !math::IsFinite(value.z)) {
            return false;
        }
    }

    return true;
}

bool ClothMappingIndicesValid(Span<const uint32> indices, usize vertexCount) noexcept {
    if (indices.Size() % 3 != 0) {
        return false;
    }

    for (const uint32 index : indices) {
        if (index >= vertexCount) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ValidateClothMappingInput(const ClothMappingInput& input) noexcept {
    if (input.sourceIndices.IsEmpty() || input.targetPositions.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize targetCount = input.targetPositions.Size();
    const bool tangentsValid =
        input.targetTangents.IsEmpty() || input.targetTangents.Size() == targetCount;
    const bool maxDistancesValid =
        input.maxDistances.IsEmpty() || input.maxDistances.Size() == input.sourcePositions.Size();
    if (input.targetNormals.Size() != targetCount || !tangentsValid || !maxDistancesValid ||
        input.sourcePositions.Size() > ClothMappingMaxSourceVertices ||
        !ClothMappingIndicesValid(input.targetIndices, targetCount) ||
        !ClothMappingIndicesValid(input.sourceIndices, input.sourcePositions.Size()) ||
        !ClothMappingFinite(input.targetPositions) || !ClothMappingFinite(input.targetNormals) ||
        !ClothMappingFinite(input.targetTangents) || !ClothMappingFinite(input.sourcePositions)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<ClothMappingOutcome>
GenerateClothMeshToMeshMappings(const ClothMappingInput& input, Allocator& scratch,
                                Array<ClothRenderMapping>& out) noexcept {
    out.Clear();
    ClothMappingOutcome outcome;
    if (input.sourceIndices.IsEmpty() || input.targetPositions.IsEmpty()) {
        return Result<ClothMappingOutcome>::Success(outcome);
    }

    if (auto valid = ValidateClothMappingInput(input); !valid) {
        return Result<ClothMappingOutcome>::Failure(valid.Error());
    }

    const usize targetCount = input.targetPositions.Size();

    Array<Vec3> averagedNormals(scratch);
    if (auto averaged = ClothMappingAveragedNormals(input.sourcePositions, input.sourceIndices,
                                                    averagedNormals);
        !averaged) {
        return Result<ClothMappingOutcome>::Failure(averaged.Error());
    }

    ClothMappingSource source;
    source.positions = input.sourcePositions;
    source.indices = input.sourceIndices;
    source.normals = averagedNormals.View();
    // 가까운 삼각형·후보 상자 탐색 격자다(전수와 같은 결과 — 8.12절).
    ClothTriangleGrid grid(scratch);
    if (auto built = grid.Build(input.sourcePositions, input.sourceIndices); !built) {
        return Result<ClothMappingOutcome>::Failure(built.Error());
    }

    if (input.multipleInfluences) {
        if (auto resized = out.TryResize(targetCount * ClothMappingMultipleInfluences); !resized) {
            return Result<ClothMappingOutcome>::Failure(resized.Error());
        }

        Array<int32> candidates(scratch);
        for (usize vertex = 0; vertex < targetCount; ++vertex) {
            const ClothMappingVertex target = ClothMappingTargetVertex(input, vertex);
            Span<ClothRenderMapping> slots = out.View().Slice(
                vertex * ClothMappingMultipleInfluences, ClothMappingMultipleInfluences);
            if (auto mapped = ClothMappingMultiple(target, source, grid, input.kernelRadius,
                                                   candidates, slots);
                !mapped) {
                return Result<ClothMappingOutcome>::Failure(mapped.Error());
            }
        }

        outcome.degenerate = ClothMappingFixZeroWeights(input, source, grid, out.View());
    } else {
        if (auto resized = out.TryResize(targetCount); !resized) {
            return Result<ClothMappingOutcome>::Failure(resized.Error());
        }

        for (usize vertex = 0; vertex < targetCount; ++vertex) {
            out[vertex] = ClothRenderMapping{};
            const ClothMappingVertex target = ClothMappingTargetVertex(input, vertex);
            const usize closest = grid.ClosestTriangle(cloth_math::ToDouble(target.position));
            if (!ClothMappingSingle(target, source, closest, out[vertex])) {
                outcome.degenerate = true;
            }
        }
    }

    ClothMappingContributions(input, out.View());
    return Result<ClothMappingOutcome>::Success(outcome);
}

} // namespace rocks
