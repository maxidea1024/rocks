#include "ClothBarycentric.h"

#include <Base/NumericLimits.h>
#include <Cloth/ClothMath.h>
#include <Cloth/ClothUeAlgo.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks {

namespace {

// 근·극값 후보 최대 수다(UE MaxNumRootsAndExtrema — 극값 둘 + 근 셋).
constexpr int32 ClothMappingMaxRoots = 5;

// 근 후보를 버리는 거리 배수다(UE "3.0f * DistanceToTriangle").
constexpr float ClothMappingRootDistanceScale = 3.0f;

// 극값을 근 후보로 받는 함수값 허용 비율이다(UE CloseToZeroTolerance의 0.1).
constexpr double ClothMappingExtremaTolerance = 0.1;

// UE UE_PI·UE_HALF_SQRT_3은 float 상수다(double 식에서 float 값이 넓혀진다).
constexpr float ClothMappingUePi = 3.1415926535897932f;
constexpr float ClothMappingUeHalfSqrt3 = 0.86602540378443864676372317075294f;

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

} // namespace

// UE GetPointBaryAndDistWithNormals: 법선 방향으로 늘린 삼각형 위 무게중심과 법선 거리(8.6절).
Vec4 ClothBaryAndDistWithNormals(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& inputNa,
                                 const Vec3& inputNb, const Vec3& inputNc,
                                 const Vec3& point) noexcept {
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

} // namespace rocks
