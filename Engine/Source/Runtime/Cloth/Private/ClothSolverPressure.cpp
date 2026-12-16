#include "ClothSolverInternal.h"

#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::cloth_solver {

namespace {

// UE ClothingSimulationSolver WorldScale다(설정 값은 m 기준, solver는 cm — 9.7.1절).
constexpr float ClothPressureWorldScale = 100.0f;
// UE FPBDFlatWeightMapView::HasWeightMap의 UE_KINDA_SMALL_NUMBER다.
constexpr float ClothPressureWeightMapRangeThreshold = 1.0e-4f;
// Chaos TVector::SafeNormalize 기본 epsilon(제곱 길이)이다.
constexpr float ClothPressureSafeNormalizeEpsilon = 1.0e-4f;
// UE CalculateForceLowLevel 난류 계수 문턱(UE_SMALL_NUMBER)이다.
constexpr float ClothPressureTurbulenceThreshold = 1.0e-8f;
// 삼각형 요소의 꼭짓점 수다(map 평균의 나눗수 — UE CalculateMapValues Valence).
constexpr uint32 ClothPressureElementValence = 3;
// UE CalculateForce 면 속도 계수 (FSolverReal)(1. / 3.)다.
constexpr float ClothPressureOneThird = static_cast<float>(1.0 / 3.0);
// 압력 항의 넓이 계수(두 배 넓이 × 0.5)다.
constexpr float ClothPressureHalf = 0.5f;
// CX6a 전 공기역학 값이다(CXD23): qρ·drag·lift 0, 바람 0, 난류 비율은 UE 기본 1.
constexpr float ClothPressureQuarterRho = 0.0f;
constexpr float ClothPressureDrag = 0.0f;
constexpr float ClothPressureLift = 0.0f;
constexpr float ClothPressureOuterDrag = 0.0f;
constexpr float ClothPressureOuterLift = 0.0f;
constexpr float ClothPressureTurbulenceRatio = 1.0f;

// UE CalculateForce·CalculateForceLowLevel이다(9.7.3절). xa·xb·xc와 va·vb·vc는 요소 꼭짓점의 x·v다.
Vec3 ClothPressureElementForce(const Vec3& xa, const Vec3& xb, const Vec3& xc, const Vec3& va,
                               const Vec3& vb, const Vec3& vc, const Vec3& wind,
                               float pressure) noexcept {
    // 법선은 Cross(x_c − x_a, x_b − x_a)다(감김의 반대 — 9.2.7절 면 법선과 같다).
    Vec3 normal = Cross(xc - xa, xb - xa);
    const float squareSum = normal.LengthSquared();
    float doubleArea = 0.0f;
    if (squareSum < ClothPressureSafeNormalizeEpsilon) {
        normal = Vec3(1.0f, 0.0f, 0.0f);
    } else {
        doubleArea = math::Sqrt(squareSum);
        normal = normal / doubleArea;
    }

    const Vec3 surfaceVelocity = ClothPressureOneThird * ((va + vb) + vc);
    const Vec3 velocity = wind - surfaceVelocity;
    const float vDotN = Dot(velocity, normal);
    const float vSquare = Dot(velocity, velocity);
    const float turbulence = vSquare > ClothPressureTurbulenceThreshold
                                 ? (1.0f - ClothPressureTurbulenceRatio) / math::Sqrt(vSquare) +
                                       ClothPressureTurbulenceRatio
                                 : 1.0f;
    // 흐름은 삼각형 어느 쪽에도 닿을 수 있어 VDotN 부호로 안·바깥 계수를 고른다.
    const Vec3 aerodynamic =
        vDotN >= 0.0f ? ((ClothPressureDrag - ClothPressureLift) * vDotN) * velocity +
                            (ClothPressureLift * vSquare) * normal
                      : ((ClothPressureOuterLift - ClothPressureOuterDrag) * vDotN) * velocity -
                            (ClothPressureOuterLift * vSquare) * normal;
    return ((ClothPressureQuarterRho * doubleArea) * turbulence) * aerodynamic +
           ((doubleArea * ClothPressureHalf) * pressure) * normal;
}

} // namespace

Result<void> BuildLodPressure(ClothSolverLod& lod, const ClothSimMesh& mesh) noexcept {
    ClothPressureField& field = lod.pressure;
    const usize elementCount = lod.triangles.Size() / ClothPressureElementValence;
    field.weights.Clear();
    if (auto resized = field.forces.TryResize(elementCount); !resized) {
        return resized;
    }

    if (auto resized = field.accelerations.TryResize(lod.count); !resized) {
        return resized;
    }

    const Array<float>* map = FindWeightMap(mesh, ClothWeightTarget::Pressure, lod.count);
    if (map == nullptr || elementCount == 0) {
        return Result<void>::Success();
    }

    if (auto resized = field.weights.TryResize(elementCount); !resized) {
        return resized;
    }

    // UE FPBDFlatWeightMap::CalculateMapValues: 0에서 꼭짓점 차례로 clamp01을 더하고 3으로 나눈다.
    for (usize element = 0; element < elementCount; ++element) {
        float weight = 0.0f;
        for (uint32 corner = 0; corner < ClothPressureElementValence; ++corner) {
            const uint32 vertex = lod.triangles[element * ClothPressureElementValence + corner];
            weight += ClothClamp((*map)[vertex], 0.0f, 1.0f);
        }

        field.weights[element] = weight / static_cast<float>(ClothPressureElementValence);
    }

    return Result<void>::Success();
}

bool UpdatePressureAccelerations(const ClothSolverState& state, ClothSolverLod& lod,
                                 const ClothWeightedValue& pressure, const Vec3& gravity,
                                 const ClothFictitiousForce& fictitious) noexcept {
    // 9.7.1절: 값/100(성분 나눗셈), 표 값은 offset·range다.
    const float low = pressure.low / ClothPressureWorldScale;
    const float high = pressure.high / ClothPressureWorldScale;
    const float range = high - low;
    // UE IsActive의 압력 쪽: low ≠ 0 또는 low + range ≠ 0(NaN이면 켜짐).
    if (!(low != 0.0f || low + range != 0.0f)) {
        return false;
    }

    ClothPressureField& field = lod.pressure;
    const bool usesMap =
        field.weights.Size() != 0 && ClothAbs(range) > ClothPressureWeightMapRangeThreshold;
    const Vec3 wind(0.0f, 0.0f, 0.0f);
    const uint32 begin = lod.offset;
    const usize elementCount = field.forces.Size();
    for (usize element = 0; element < elementCount; ++element) {
        const usize first = element * ClothPressureElementValence;
        const uint32 a = begin + lod.triangles[first];
        const uint32 b = begin + lod.triangles[first + 1];
        const uint32 c = begin + lod.triangles[first + 2];
        const float cp = usesMap ? low + range * field.weights[element] : low;
        field.forces[element] = ClothPressureElementForce(
            state.x[a], state.x[b], state.x[c], state.v[a], state.v[b], state.v[c], wind, cp);
    }

    // 9.7.4절: 입자마다 중력 + 외력(10.4.2절)에서 시작해 요소 번호 오름차순으로 invM × 힘을
    // 더한다(UE Apply — PointToTriangleMap 순서). 요소를 차례로 돌며 세 꼭짓점에 더해도 입자마다
    // 순서가 같다.
    for (uint32 i = 0; i < lod.count; ++i) {
        field.accelerations[i] = ClothBaseAcceleration(state, begin + i, gravity, fictitious);
    }

    for (usize element = 0; element < elementCount; ++element) {
        const Vec3& force = field.forces[element];
        for (uint32 corner = 0; corner < ClothPressureElementValence; ++corner) {
            const uint32 local = lod.triangles[element * ClothPressureElementValence + corner];
            const float inverseMass = state.invM[begin + local];
            if (inverseMass != 0.0f) {
                field.accelerations[local] += inverseMass * force;
            }
        }
    }

    return true;
}

} // namespace rocks::cloth_solver
