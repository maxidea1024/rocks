#include <MeshTools/Clothing/ClothMeshToMeshMapping.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include "ClothMath.h"
#include "ClothUeAlgo.h"

namespace rocks {

namespace {

// 원천 정점 번호가 uint16 칸에 들어가는 최대 정점 수다(번호 0..0xFFFF).
constexpr usize ClothMappingMaxSourceVertices = 0x10000;

// 근·극값 후보 최대 수다(UE MaxNumRootsAndExtrema — 극값 둘 + 근 셋).
constexpr int32 ClothMappingMaxRoots = 5;

// 근 후보를 버리는 거리 배수다(UE "3.0f * DistanceToTriangle").
constexpr float ClothMappingRootDistanceScale = 3.0f;

// 극값을 근 후보로 받는 함수값 허용 비율이다(UE CloseToZeroTolerance의 0.1).
constexpr double ClothMappingExtremaTolerance = 0.1;

// UE UE_PI·UE_HALF_SQRT_3은 float 상수다(double 식에서 float 값이 넓혀진다).
constexpr float ClothMappingUePi = 3.1415926535897932f;
constexpr float ClothMappingUeHalfSqrt3 = 0.86602540378443864676372317075294f;

// 고정 정점 문턱이다(UE FPointWeightMap::IsBelowThreshold 기본 0.1).
constexpr float ClothMappingStaticThreshold = 0.1f;

// 칸 없음 표시다(UE INDEX_NONE).
constexpr int32 ClothMappingNoTriangle = -1;

// (삼각형 첫 index 위치, float 거리)다(UE TPair<int32, float> TriangleDistance).
struct ClothMappingNearTriangle {
    int32 baseIndex = ClothMappingNoTriangle;
    float distance = 0.0f;
};

// UE FMath::Abs(double).
double ClothMappingAbs(double value) noexcept {
    return value < 0.0 ? -value : value;
}

// UE FMath::Acos(double): [−1, 1]로 자른 뒤 acos다. NaN도 1로 간다(비교가 모두 거짓).
double ClothMappingAcos(double value) noexcept {
    const double clamped = value < -1.0 ? -1.0 : (value < 1.0 ? value : 1.0);
    return deterministic::Acos(clamped);
}

// UE GetPointBaryAndDist: 평면 투영 무게중심(double 계산을 float로)과 float 평면 거리.
Vec4 ClothMappingBaryAndDist(const Vec3& a, const Vec3& b, const Vec3& c,
                             const Vec3& point) noexcept {
    const cloth_math::Plane<float> plane = cloth_math::PlaneFromPoints(a, b, c);
    const Vec3 pointOnPlane = cloth_math::PointPlaneProject(point, plane);
    const Vec3 bary = cloth_math::ToFloat(cloth_math::ComputeBaryCentric2D(
        cloth_math::ToDouble(pointOnPlane), cloth_math::ToDouble(a), cloth_math::ToDouble(b),
        cloth_math::ToDouble(c)));
    return Vec4(bary, cloth_math::PlaneDot(plane, point));
}

// UE TripleProduct: float A | (B ^ C)를 double로.
double ClothMappingTripleProduct(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    return static_cast<double>(Dot(a, Cross(b, c)));
}

// UE QuadraticRoots: x² + Ax + B = 0의 실근(0 또는 2개).
int32 ClothMappingQuadraticRoots(double a, double b, double* result) noexcept {
    double d = 0.25 * a * a - b;
    if (d >= 0.0) {
        d = math::Sqrt(d);
        result[0] = -0.5 * a - d;
        result[1] = -0.5 * a + d;
        return 2;
    }

    return 0;
}

// UE CubicRoots: x³ + Ax² + Bx + C = 0의 실근(Viète 삼각 공식 — 1–3개).
int32 ClothMappingCubicRoots(double a, double b, double c, double* result) noexcept {
    const double a2 = a * a;
    double p = (a2 - 3.0 * b) / 9.0;
    const double q = (a * (2.0 * a2 - 9.0 * b) + 27.0 * c) / 54.0;
    const double p3 = p * p * p;
    const double q2 = q * q;
    if (q2 <= (p3 + static_cast<double>(cloth_math::SmallNumber))) {
        double t = q / math::Sqrt(p3);
        t = ClothMappingAcos(t);
        a /= 3.0;
        p = -2.0 * math::Sqrt(p);
        const double twoPi = 2.0 * static_cast<double>(ClothMappingUePi);
        result[0] = p * deterministic::Cos(t / 3.0) - a;
        result[1] = p * deterministic::Cos((t + twoPi) / 3.0) - a;
        result[2] = p * deterministic::Cos((t - twoPi) / 3.0) - a;
        return 3;
    }

    double r1 = deterministic::Pow(ClothMappingAbs(q) + math::Sqrt(q2 - p3), 1.0 / 3.0);
    if (q > 0.0) {
        r1 = -r1;
    }

    // UE는 R_1이 아니라 A를 본다(원본 그대로).
    double r2 = 0.0;
    if (!cloth_math::IsNearlyZero(a, cloth_math::DoubleSmallNumber)) {
        r2 = p / r1;
    }

    a /= 3.0;
    result[0] = (r1 + r2) - a;
    if (!cloth_math::IsNearlyZero(static_cast<double>(ClothMappingUeHalfSqrt3) * (r1 - r2),
                                  cloth_math::DoubleSmallNumber)) {
        return 1;
    }

    result[1] = -0.5 * (r1 + r2) - a;
    return 2;
}

// UE QuadraticSolve: Ax² + Bx + C = 0(계수 0 처리 포함).
int32 ClothMappingQuadraticSolve(double a, double b, double c, double* out) noexcept {
    if (cloth_math::IsNearlyZero(a, cloth_math::DoubleSmallNumber)) {
        if (cloth_math::IsNearlyZero(b, cloth_math::DoubleSmallNumber)) {
            return 0;
        }

        out[0] = -c / b;
        return 1;
    }

    return ClothMappingQuadraticRoots(b / a, c / a, out);
}

// UE CubicSolve: Ax³ + Bx² + Cx + D = 0(계수 0 처리 포함).
int32 ClothMappingCubicSolve(const double (&coeffs)[4], double* out) noexcept {
    if (cloth_math::IsNearlyZero(coeffs[0], cloth_math::DoubleSmallNumber)) {
        return ClothMappingQuadraticSolve(coeffs[1], coeffs[2], coeffs[3], out);
    }

    return ClothMappingCubicRoots(coeffs[1] / coeffs[0], coeffs[2] / coeffs[0],
                                  coeffs[3] / coeffs[0], out);
}

// UE CoplanarityParam: 점이 {A + wNA, B + wNB, C + wNC} 평면에 놓이는 w 후보를 |w| 오름차순으로
// 쓴다.
int32 ClothMappingCoplanarityParam(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& offsetA,
                                   const Vec3& offsetB, const Vec3& offsetC, const Vec3& point,
                                   double (&out)[ClothMappingMaxRoots]) noexcept {
    const Vec3 pa = cloth_math::Sub(a, point);
    const Vec3 pb = cloth_math::Sub(b, point);
    const Vec3 pc = cloth_math::Sub(c, point);
    const double coeffs[4] = {ClothMappingTripleProduct(offsetA, offsetB, offsetC),
                              ClothMappingTripleProduct(pa, offsetB, offsetC) +
                                  ClothMappingTripleProduct(offsetA, pb, offsetC) +
                                  ClothMappingTripleProduct(offsetA, offsetB, pc),
                              ClothMappingTripleProduct(pa, pb, offsetC) +
                                  ClothMappingTripleProduct(pa, offsetB, pc) +
                                  ClothMappingTripleProduct(offsetA, pb, pc),
                              ClothMappingTripleProduct(pa, pb, pc)};

    if (cloth_math::IsNearlyZero(coeffs[3], static_cast<double>(cloth_math::SmallNumber))) {
        const cloth_math::Plane<float> plane = cloth_math::PlaneFromPoints(a, b, c);
        out[0] = -static_cast<double>(cloth_math::PlaneDot(plane, point));
        return 1;
    }

    // 도함수 0이고 함수값이 0에 가까운 점(근에 가까운 중근)을 먼저 모은다.
    const double closeToZeroTolerance =
        ClothMappingExtremaTolerance * (ClothMappingAbs(coeffs[0]) + ClothMappingAbs(coeffs[1]) +
                                        ClothMappingAbs(coeffs[2]) + ClothMappingAbs(coeffs[3]));
    double extrema[2] = {0.0, 0.0};
    const int32 extremaCount =
        ClothMappingQuadraticSolve(3.0 * coeffs[0], 2.0 * coeffs[1], coeffs[2], extrema);
    int32 used = 0;
    for (int32 index = 0; index < extremaCount; ++index) {
        const double x = extrema[index];
        const double value = coeffs[0] * x * x * x + coeffs[1] * x * x + coeffs[2] * x + coeffs[3];
        if (cloth_math::IsNearlyZero(value, closeToZeroTolerance)) {
            out[used++] = extrema[index];
        }
    }

    double roots[3] = {0.0, 0.0, 0.0};
    const int32 rootCount = ClothMappingCubicSolve(coeffs, roots);
    for (int32 index = 0; index < rootCount; ++index) {
        out[used + index] = roots[index];
    }

    const int32 total = used + rootCount;
    cloth_ue_algo::IntroSort(Span<double>(out, static_cast<usize>(total)),
                             [](const double& left, const double& right) noexcept {
                                 return ClothMappingAbs(left) < ClothMappingAbs(right);
                             });
    return total;
}

// UE GetPointBaryAndDistWithNormals: 법선 방향으로 늘린 삼각형 위 무게중심과 법선 거리(8.6절).
Vec4 ClothMappingBaryAndDistWithNormals(const Vec3& a, const Vec3& b, const Vec3& c,
                                        const Vec3& inputNa, const Vec3& inputNb,
                                        const Vec3& inputNc, const Vec3& point) noexcept {
    // 셰이더 쪽 법선과 반대라 뒤집어 쓴다(UE 그대로).
    const Vec3 useNa(-inputNa.x, -inputNa.y, -inputNa.z);
    const Vec3 useNb(-inputNb.x, -inputNb.y, -inputNb.z);
    const Vec3 useNc(-inputNc.x, -inputNc.y, -inputNc.z);

    double w[ClothMappingMaxRoots] = {0.0, 0.0, 0.0, 0.0, 0.0};
    const int32 paramCount = ClothMappingCoplanarityParam(a, b, c, useNa, useNb, useNc, point, w);
    if (paramCount == 0) {
        return ClothMappingBaryAndDist(a, b, c, point);
    }

    const Vec3 closest = cloth_math::ToFloat(cloth_math::ClosestPointOnTriangleToPoint(
        cloth_math::ToDouble(point), cloth_math::ToDouble(a), cloth_math::ToDouble(b),
        cloth_math::ToDouble(c)));
    const float distanceToTriangle = cloth_math::Distance(point, closest);

    // UE는 해가 있어도 거리² 비교가 한 번도 참이 아니면(NaN·inf 거리) 값을 쓰지 않는다 — 기본 생성
    // FVector4f (0, 0, 0, 1)이 남는다(Vector4.h).
    Vec4 baryAndDist(0.0f, 0.0f, 0.0f, 1.0f);
    float minDistanceSq = NumericLimits<float>::Max();
    bool solutionFound = false;
    for (int32 index = 0; index < paramCount; ++index) {
        if (ClothMappingAbs(w[index]) >
            static_cast<double>(ClothMappingRootDistanceScale * distanceToTriangle)) {
            continue;
        }

        const float scale = static_cast<float>(w[index]);
        const Vec3 aw = cloth_math::Add(a, cloth_math::Scale(useNa, scale));
        const Vec3 bw = cloth_math::Add(b, cloth_math::Scale(useNb, scale));
        const Vec3 cw = cloth_math::Add(c, cloth_math::Scale(useNc, scale));
        const cloth_math::Plane<float> plane = cloth_math::PlaneFromPoints(aw, bw, cw);
        const Vec3 pointOnPlane = cloth_math::PointPlaneProject(point, plane);

        const Vec3d awd = cloth_math::ToDouble(aw);
        const Vec3d bwd = cloth_math::ToDouble(bw);
        const Vec3d cwd = cloth_math::ToDouble(cw);
        const Vec3d triNorm = Cross(cloth_math::Sub(bwd, awd), cloth_math::Sub(cwd, awd));
        if (cloth_math::SizeSquared(triNorm) <= cloth_math::DoubleSmallNumber) {
            continue;
        }

        const Vec3 bary = cloth_math::ToFloat(
            cloth_math::ComputeBaryCentric2D(cloth_math::ToDouble(pointOnPlane), awd, bwd, cwd));
        solutionFound = true;
        if (bary.x >= 0.0f && bary.x <= 1.0f && bary.y >= 0.0f && bary.y <= 1.0f &&
            bary.z >= 0.0f && bary.z <= 1.0f) {
            baryAndDist = Vec4(bary, scale);
            break;
        }

        const double dx = static_cast<double>(bary.x) - 0.5;
        const double dy = static_cast<double>(bary.y) - 0.5;
        const double dz = static_cast<double>(bary.z) - 0.5;
        const float distanceSq = static_cast<float>(dx * dx + dy * dy + dz * dz);
        if (distanceSq < minDistanceSq) {
            baryAndDist = Vec4(bary, scale);
            minDistanceSq = distanceSq;
        }
    }

    bool requireFallback = true;
    if (solutionFound) {
        const float wValue = baryAndDist.w;
        const Vec3 termA =
            cloth_math::Scale(cloth_math::Add(a, cloth_math::Scale(useNa, wValue)), baryAndDist.x);
        const Vec3 termB =
            cloth_math::Scale(cloth_math::Add(b, cloth_math::Scale(useNb, wValue)), baryAndDist.y);
        const Vec3 termC =
            cloth_math::Scale(cloth_math::Add(c, cloth_math::Scale(useNc, wValue)), baryAndDist.z);
        const Vec3 reprojected = cloth_math::Add(cloth_math::Add(termA, termB), termC);
        const float distance = cloth_math::Distance(point, reprojected);
        requireFallback = !cloth_math::IsNearlyZero(distance, cloth_math::KindaSmallNumber);
    }

    if (requireFallback) {
        return ClothMappingBaryAndDist(a, b, c, point);
    }

    return baryAndDist;
}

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

// UE GetBestTriangleBaseIndex를 모든 삼각형 오름차순으로 본다(BVH 후보도 같은 최근접을 담는다 —
// 같은 거리일 때만 다를 수 있다, CXD16). 거리²는 double을 float로 바꿔 엄격히 작을 때 바꾼다.
usize ClothMappingClosestTriangle(const ClothMappingSource& source, const Vec3& position) noexcept {
    const Vec3d point = cloth_math::ToDouble(position);
    float minimumDistanceSq = NumericLimits<float>::Max();
    usize closest = 0;
    const usize triangleCount = source.indices.Size() / 3;
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const usize baseIndex = triangle * 3;
        const Vec3d a = cloth_math::ToDouble(source.positions[source.indices[baseIndex]]);
        const Vec3d b = cloth_math::ToDouble(source.positions[source.indices[baseIndex + 1]]);
        const Vec3d c = cloth_math::ToDouble(source.positions[source.indices[baseIndex + 2]]);
        const Vec3d onTriangle = cloth_math::ClosestPointOnTriangleToPoint(point, a, b, c);
        const float distanceSq =
            static_cast<float>(cloth_math::SizeSquared(cloth_math::Sub(onTriangle, point)));
        if (distanceSq < minimumDistanceSq) {
            minimumDistanceSq = distanceSq;
            closest = baseIndex;
        }
    }

    return closest;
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
        ClothMappingBaryAndDistWithNormals(a, b, c, na, nb, nc, vertex.position);
    out.normalBaryCoordsAndDist = ClothMappingBaryAndDistWithNormals(
        a, b, c, na, nb, nc, cloth_math::Add(vertex.position, vertex.normal));
    out.tangentBaryCoordsAndDist = ClothMappingBaryAndDistWithNormals(
        a, b, c, na, nb, nc, cloth_math::Add(vertex.position, vertex.tangent));
    out.sourceIndices[0] = static_cast<uint16>(indexA);
    out.sourceIndices[1] = static_cast<uint16>(indexB);
    out.sourceIndices[2] = static_cast<uint16>(indexC);
    out.sourceIndices[3] = 0;
    out.weight = 1.0f;
    return true;
}

// Chaos TAABB::Intersects: 경계 포함(한 축이라도 넘을 때만 배제).
bool ClothMappingBoxesOverlap(const Vec3d& minA, const Vec3d& maxA, const Vec3d& minB,
                              const Vec3d& maxB) noexcept {
    if (maxA.x < minB.x || minA.x > maxB.x) {
        return false;
    }

    if (maxA.y < minB.y || minA.y > maxB.y) {
        return false;
    }

    return !(maxA.z < minB.z || minA.z > maxB.z);
}

double ClothMappingMin(double a, double b) noexcept {
    return a < b ? a : b;
}

double ClothMappingMax(double a, double b) noexcept {
    return a > b ? a : b;
}

// 상자와 겹치는 원천 삼각형 번호를 오름차순으로 candidates에 쓴다(UE BVH.FindAllIntersections의
// 원소 — 순서는 번호 오름차순, CXD16).
Result<void> ClothMappingGatherOverlaps(const ClothMappingSource& source, const Vec3d& boxMin,
                                        const Vec3d& boxMax, Array<int32>& candidates) noexcept {
    candidates.Clear();
    const usize triangleCount = source.indices.Size() / 3;
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        const Vec3d a = cloth_math::ToDouble(source.positions[source.indices[triangle * 3]]);
        const Vec3d b = cloth_math::ToDouble(source.positions[source.indices[triangle * 3 + 1]]);
        const Vec3d c = cloth_math::ToDouble(source.positions[source.indices[triangle * 3 + 2]]);
        const Vec3d triangleMin(ClothMappingMin(ClothMappingMin(a.x, b.x), c.x),
                                ClothMappingMin(ClothMappingMin(a.y, b.y), c.y),
                                ClothMappingMin(ClothMappingMin(a.z, b.z), c.z));
        const Vec3d triangleMax(ClothMappingMax(ClothMappingMax(a.x, b.x), c.x),
                                ClothMappingMax(ClothMappingMax(a.y, b.y), c.y),
                                ClothMappingMax(ClothMappingMax(a.z, b.z), c.z));
        if (ClothMappingBoxesOverlap(triangleMin, triangleMax, boxMin, boxMax)) {
            if (auto pushed = candidates.TryPushBack(static_cast<int32>(triangle)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// UE FindCandidateTriangles(InTolerance = KINDA_SMALL_NUMBER): 삼각형이 100개를 넘을 때만 후보를
// 만든다.
Result<void> ClothMappingCandidates(const ClothMappingSource& source, const Vec3d& point,
                                    Array<int32>& candidates) noexcept {
    candidates.Clear();
    if (source.indices.Size() / 3 <= ClothBvhTriangleThreshold) {
        return Result<void>::Success();
    }

    const double tolerance = static_cast<double>(cloth_math::KindaSmallNumber);
    Vec3d boxMin(point.x - tolerance, point.y - tolerance, point.z - tolerance);
    Vec3d boxMax(point.x + tolerance, point.y + tolerance, point.z + tolerance);
    if (auto gathered = ClothMappingGatherOverlaps(source, boxMin, boxMax, candidates); !gathered) {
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
    return ClothMappingGatherOverlaps(source, boxMin, boxMax, candidates);
}

// UE GetNBestTrianglesBaseIndices<5>: 칸 순서는 최대 heap 배치 그대로다.
Result<void> ClothMappingNearestTriangles(
    const ClothMappingSource& source, const Vec3d& point, Array<int32>& candidates,
    ClothMappingNearTriangle (&nearest)[ClothMappingMultipleInfluences]) noexcept {
    if (auto gathered = ClothMappingCandidates(source, point, candidates); !gathered) {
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
                                  const ClothMappingSource& source, float kernelRadius,
                                  Array<int32>& candidates,
                                  Span<ClothRenderMapping> slots) noexcept {
    ClothMappingNearTriangle nearest[ClothMappingMultipleInfluences];
    if (auto found = ClothMappingNearestTriangles(source, cloth_math::ToDouble(vertex.position),
                                                  candidates, nearest);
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
        const usize closest = ClothMappingClosestTriangle(source, target.position);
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

Result<ClothMappingOutcome>
GenerateClothMeshToMeshMappings(const ClothMappingInput& input, Allocator& scratch,
                                Array<ClothRenderMapping>& out) noexcept {
    out.Clear();
    ClothMappingOutcome outcome;
    if (input.sourceIndices.IsEmpty() || input.targetPositions.IsEmpty()) {
        return Result<ClothMappingOutcome>::Success(outcome);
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
        return Result<ClothMappingOutcome>::Failure(ErrorCode::InvalidArgument);
    }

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

    if (input.multipleInfluences) {
        if (auto resized = out.TryResize(targetCount * ClothMappingMultipleInfluences); !resized) {
            return Result<ClothMappingOutcome>::Failure(resized.Error());
        }

        Array<int32> candidates(scratch);
        for (usize vertex = 0; vertex < targetCount; ++vertex) {
            const ClothMappingVertex target = ClothMappingTargetVertex(input, vertex);
            Span<ClothRenderMapping> slots = out.View().Slice(
                vertex * ClothMappingMultipleInfluences, ClothMappingMultipleInfluences);
            if (auto mapped =
                    ClothMappingMultiple(target, source, input.kernelRadius, candidates, slots);
                !mapped) {
                return Result<ClothMappingOutcome>::Failure(mapped.Error());
            }
        }

        outcome.degenerate = ClothMappingFixZeroWeights(input, source, out.View());
    } else {
        if (auto resized = out.TryResize(targetCount); !resized) {
            return Result<ClothMappingOutcome>::Failure(resized.Error());
        }

        for (usize vertex = 0; vertex < targetCount; ++vertex) {
            out[vertex] = ClothRenderMapping{};
            const ClothMappingVertex target = ClothMappingTargetVertex(input, vertex);
            const usize closest = ClothMappingClosestTriangle(source, target.position);
            if (!ClothMappingSingle(target, source, closest, out[vertex])) {
                outcome.degenerate = true;
            }
        }
    }

    ClothMappingContributions(input, out.View());
    return Result<ClothMappingOutcome>::Success(outcome);
}

} // namespace rocks
