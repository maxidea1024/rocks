#include "ClothSolverInternal.h"

#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::cloth_solver {

namespace {

// UE FPBDFlatWeightMapView::HasWeightMap의 UE_KINDA_SMALL_NUMBER다.
constexpr float ClothFieldWeightMapRangeThreshold = 1.0e-4f;
// Chaos TVector::SafeNormalize 기본 epsilon(제곱 길이)이다.
constexpr float ClothFieldSafeNormalizeEpsilon = 1.0e-4f;
// UE CalculateForceLowLevel 난류 계수 문턱(UE_SMALL_NUMBER)이다.
constexpr float ClothFieldTurbulenceThreshold = 1.0e-8f;
// 삼각형 요소의 꼭짓점 수다(map 평균의 나눗수 — UE CalculateMapValues Valence).
constexpr uint32 ClothFieldElementValence = 3;
// UE CalculateForce 면 속도 계수 (FSolverReal)(1. / 3.)다.
constexpr float ClothFieldOneThird = static_cast<float>(1.0 / 3.0);
// 압력 항의 넓이 계수(두 배 넓이 × 0.5)다.
constexpr float ClothFieldHalf = 0.5f;
// 난류 비율 Tr이다(legacy 설정 변환에 속성이 없어 UE DefaultTurbulenceRatio — 12.2.2절).
constexpr float ClothFieldTurbulenceRatio = 1.0f;
// UE MinCoefficient·MaxCoefficient(drag·lift 자르기)다.
constexpr float ClothFieldMinCoefficient = 0.0f;
constexpr float ClothFieldMaxCoefficient = 10.0f;
// UE FMath::Cube(WorldScale) = 100.f³(정확)다(공기 밀도 kg/m³ → kg/cm³).
constexpr float ClothFieldDensityScale = ClothWorldScale * ClothWorldScale * ClothWorldScale;
static_assert(ClothFieldDensityScale == 1.0e6f);
// UE OneQuarter(qρ = ρ × 0.25f)다.
constexpr float ClothFieldOneQuarter = 0.25f;

// 요소 t의 계수 값이다(UE FPBDFlatWeightMap::GetValue).
float ClothFieldElementValue(const ClothFieldCoefficient& coefficient, usize element) noexcept {
    return coefficient.weights != nullptr
               ? coefficient.low + coefficient.range * (*coefficient.weights)[element]
               : coefficient.low;
}

// map 쓰기(UE HasWeightMap — map 있음 ∧ |range| > 1e-4)면 요소 평균을 가리킨다.
ClothFieldCoefficient ClothFieldMakeCoefficient(float low, float high,
                                                const Array<float>& weights) noexcept {
    ClothFieldCoefficient coefficient;
    coefficient.low = low;
    coefficient.range = high - low;
    if (weights.Size() != 0 && math::Abs(coefficient.range) > ClothFieldWeightMapRangeThreshold) {
        coefficient.weights = &weights;
    }

    return coefficient;
}

// 12.2.3절 5: 공기 계수는 (low, high)를 성분마다 [0, 10]으로 자른다(UE ClampAxes — NaN → 10).
ClothFieldCoefficient ClothFieldAerodynamic(const ClothWeightedValue& value,
                                            const Array<float>& weights) noexcept {
    return ClothFieldMakeCoefficient(
        ClothClamp(value.low, ClothFieldMinCoefficient, ClothFieldMaxCoefficient),
        ClothClamp(value.high, ClothFieldMinCoefficient, ClothFieldMaxCoefficient), weights);
}

// UE IsActive의 공기 쪽 계수 조건이다(low > 0 또는 range ≠ 0).
bool ClothFieldAerodynamicActive(const ClothFieldCoefficient& coefficient) noexcept {
    return coefficient.low > 0.0f || coefficient.range != 0.0f;
}

// UE CalculateForce·CalculateForceLowLevel이다(9.7.3절·12.2.4절). xa·xb·xc와 va·vb·vc는 요소
// 꼭짓점의 x·v다.
Vec3 ClothFieldElementForce(const Vec3& xa, const Vec3& xb, const Vec3& xc, const Vec3& va,
                            const Vec3& vb, const Vec3& vc, const ClothVelocityFieldValues& values,
                            usize element) noexcept {
    // 법선은 Cross(x_c − x_a, x_b − x_a)다(감김의 반대 — 9.2.7절 면 법선과 같다).
    Vec3 normal = Cross(xc - xa, xb - xa);
    const float squareSum = normal.LengthSquared();
    float doubleArea = 0.0f;
    if (squareSum < ClothFieldSafeNormalizeEpsilon) {
        normal = Vec3(1.0f, 0.0f, 0.0f);
    } else {
        doubleArea = math::Sqrt(squareSum);
        normal = normal / doubleArea;
    }

    const float cdInner = ClothFieldElementValue(values.drag, element);
    const float cdOuter = ClothFieldElementValue(values.outerDrag, element);
    const float clInner = ClothFieldElementValue(values.lift, element);
    const float clOuter = ClothFieldElementValue(values.outerLift, element);
    const float cp = ClothFieldElementValue(values.pressure, element);
    const Vec3 surfaceVelocity = ClothFieldOneThird * ((va + vb) + vc);
    const Vec3 velocity = values.wind - surfaceVelocity;
    const float vDotN = Dot(velocity, normal);
    const float vSquare = Dot(velocity, velocity);
    const float turbulence =
        vSquare > ClothFieldTurbulenceThreshold
            ? (1.0f - ClothFieldTurbulenceRatio) / math::Sqrt(vSquare) + ClothFieldTurbulenceRatio
            : 1.0f;
    // 흐름은 삼각형 어느 쪽에도 닿을 수 있어 VDotN 부호로 안·바깥 계수를 고른다.
    const Vec3 aerodynamic =
        vDotN >= 0.0f ? ((cdInner - clInner) * vDotN) * velocity + (clInner * vSquare) * normal
                      : ((clOuter - cdOuter) * vDotN) * velocity - (clOuter * vSquare) * normal;
    return ((values.quarterRho * doubleArea) * turbulence) * aerodynamic +
           ((doubleArea * ClothFieldHalf) * cp) * normal;
}

// UE FPBDFlatWeightMap::CalculateMapValues: 0에서 꼭짓점 차례로 clamp01을 더하고 3으로 나눈다.
// map이 없거나 요소가 없으면 out은 비어 있다.
Result<void> ClothFieldBuildWeights(const ClothSolverLod& lod, const ClothSimMesh& mesh,
                                    ClothWeightTarget target, usize elementCount,
                                    Array<float>& out) noexcept {
    out.Clear();
    const Array<float>* map = FindWeightMap(mesh, target, lod.count);
    if (map == nullptr || elementCount == 0) {
        return Result<void>::Success();
    }

    if (auto resized = out.TryResize(elementCount); !resized) {
        return resized;
    }

    for (usize element = 0; element < elementCount; ++element) {
        float weight = 0.0f;
        for (uint32 corner = 0; corner < ClothFieldElementValence; ++corner) {
            const uint32 vertex = lod.triangles[element * ClothFieldElementValence + corner];
            weight += ClothClamp((*map)[vertex], 0.0f, 1.0f);
        }

        out[element] = weight / static_cast<float>(ClothFieldElementValence);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BuildLodVelocityField(ClothSolverLod& lod, const ClothSimMesh& mesh) noexcept {
    ClothVelocityField& field = lod.velocityField;
    const usize elementCount = lod.triangles.Size() / ClothFieldElementValence;
    if (auto resized = field.forces.TryResize(elementCount); !resized) {
        return resized;
    }

    if (auto resized = field.accelerations.TryResize(lod.count); !resized) {
        return resized;
    }

    struct Target {
        ClothWeightTarget target;
        Array<float>* weights;
    };

    const Target targets[] = {{ClothWeightTarget::Pressure, &field.pressureWeights},
                              {ClothWeightTarget::Drag, &field.dragWeights},
                              {ClothWeightTarget::OuterDrag, &field.outerDragWeights},
                              {ClothWeightTarget::Lift, &field.liftWeights},
                              {ClothWeightTarget::OuterLift, &field.outerLiftWeights}};
    for (const Target& entry : targets) {
        if (auto built =
                ClothFieldBuildWeights(lod, mesh, entry.target, elementCount, *entry.weights);
            !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

ClothVelocityFieldValues MakeClothVelocityFieldValues(const ClothVelocityField& field,
                                                      const ClothConfig& config,
                                                      const ClothAirInput& air) noexcept {
    ClothVelocityFieldValues values;
    // 9.7.1절: 압력은 값/100(성분 나눗셈)이다.
    values.pressure =
        ClothFieldMakeCoefficient(config.pressure.low / ClothWorldScale,
                                  config.pressure.high / ClothWorldScale, field.pressureWeights);
    // 12.2.3절 5: 바깥 값이 꺼져 있으면 안쪽 값과 안쪽 map이다(UE OuterDrag = Drag 사본).
    values.drag = ClothFieldAerodynamic(config.drag, field.dragWeights);
    values.outerDrag = config.enableOuterDrag
                           ? ClothFieldAerodynamic(config.outerDrag, field.outerDragWeights)
                           : values.drag;
    values.lift = ClothFieldAerodynamic(config.lift, field.liftWeights);
    values.outerLift = config.enableOuterLift
                           ? ClothFieldAerodynamic(config.outerLift, field.outerLiftWeights)
                           : values.lift;

    // 12.2.3절 1–3: qρ = e ? max(ρ, 0) / 1e6f × 0.25f : 0(FMath::Max — NaN·−0은 +0).
    const bool aerodynamics =
        !(config.usePointBasedWindModel && air.pointBasedWindDisablesAerodynamics);
    const float density = 0.0f < air.fluidDensity ? air.fluidDensity : 0.0f;
    const float rho = density / ClothFieldDensityScale;
    values.quarterRho = aerodynamics ? rho * ClothFieldOneQuarter : 0.0f;
    // 12.2.3절 4: 속도장 바람 = 천 바람 × 100f + solver 바람(성분마다 float)이다.
    values.wind = air.clothWind * ClothWorldScale + air.solverWind;

    // 12.2.3절 7(UE IsActive): 압력 쪽은 low ≠ 0 또는 low + range ≠ 0(NaN이면 켜짐)이다.
    const ClothFieldCoefficient& pressure = values.pressure;
    const bool pressureActive = pressure.low != 0.0f || pressure.low + pressure.range != 0.0f;
    const bool aerodynamicActive =
        values.quarterRho > 0.0f &&
        (ClothFieldAerodynamicActive(values.drag) ||
         ClothFieldAerodynamicActive(values.outerDrag) ||
         ClothFieldAerodynamicActive(values.lift) || ClothFieldAerodynamicActive(values.outerLift));
    values.enabled = pressureActive || aerodynamicActive;
    return values;
}

namespace {

// 요소 힘과 입자 가속도를 채운다(켜진 속도장 — 9.7.4절).
void ClothVelocityFieldApply(const ClothSolverState& state, ClothSolverLod& lod,
                             const ClothVelocityFieldValues& values, const Vec3& gravity,
                             const ClothFictitiousForce& fictitious,
                             const ClothPointWind& wind) noexcept {
    ClothVelocityField& field = lod.velocityField;
    const uint32 begin = lod.offset;
    const usize elementCount = field.forces.Size();
    for (usize element = 0; element < elementCount; ++element) {
        const usize first = element * ClothFieldElementValence;
        const uint32 a = begin + lod.triangles[first];
        const uint32 b = begin + lod.triangles[first + 1];
        const uint32 c = begin + lod.triangles[first + 2];
        field.forces[element] =
            ClothFieldElementForce(state.x[a], state.x[b], state.x[c], state.v[a], state.v[b],
                                   state.v[c], values, element);
    }

    // 9.7.4절: 입자마다 중력 + 외력(10.4.2절·12.2.5절)에서 시작해 요소 번호 오름차순으로 invM ×
    // 힘을 더한다(UE Apply — PointToTriangleMap 순서). 요소를 차례로 돌며 세 꼭짓점에 더해도
    // 입자마다 순서가 같다.
    // 고정 입자(invM = 0)는 외력을 계산하지 않는다(UE는 동적 입자만 force rule을 부른다 —
    // PBDEvolution.cpp:427–437, 개정 85). 읽는 쪽이 동적 입자뿐이라 칸은 0으로 둔다.
    for (uint32 i = 0; i < lod.count; ++i) {
        field.accelerations[i] =
            state.invM[begin + i] != 0.0f
                ? ClothBaseAcceleration(state, begin + i, gravity, fictitious, wind)
                : Vec3(0.0f, 0.0f, 0.0f);
    }

    for (usize element = 0; element < elementCount; ++element) {
        const Vec3& force = field.forces[element];
        for (uint32 corner = 0; corner < ClothFieldElementValence; ++corner) {
            const uint32 local = lod.triangles[element * ClothFieldElementValence + corner];
            const float inverseMass = state.invM[begin + local];
            if (inverseMass != 0.0f) {
                field.accelerations[local] += inverseMass * force;
            }
        }
    }
}

} // namespace

bool UpdateVelocityFieldAccelerations(const ClothSolverState& state, ClothSolverLod& lod,
                                      const ClothVelocityFieldValues& values, const Vec3& gravity,
                                      const ClothFictitiousForce& fictitious,
                                      const ClothPointWind& wind) noexcept {
    if (values.enabled) {
        ClothVelocityFieldApply(state, lod, values, gravity, fictitious, wind);
    }

    return values.enabled;
}

} // namespace rocks::cloth_solver
