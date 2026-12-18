#include "ClothCollisionCcd.h"
#include "ClothSolverInternal.h"

#include <Cloth/ClothMath.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::cloth_solver {

namespace {

// UE ClothingSimulationSolverDefault::SolverFrequency와 FPBDEvolution DampingFrequency(60 Hz)다.
constexpr float ClothSolverFrequency = 60.0f;
// UE UE_KINDA_SMALL_NUMBER·UE_SMALL_NUMBER(감쇠 갈래 문턱·관성 행렬식 문턱)다.
constexpr float ClothDampingFullThreshold = 1.0e-4f;
constexpr float ClothDampingZeroThreshold = 1.0e-8f;
constexpr float ClothInertiaDeterminantThreshold = 1.0e-8f;
// ln x = log2 x × ln 2, eˣ = 2^(x × log2 e)다(DeterministicMath는 밑 2만 가진다).
constexpr double ClothLn2 = 0.69314718055994530942;
constexpr double ClothLog2E = 1.44269504088896340736;
constexpr usize ClothMatrixSize = 3;

// UE TVector operator/=(Scale): 역수를 곱한다(지역 감쇠 중심·속도 — Chaos TVector<float, 3>는
// operator/=를 다시 정의하지 않는다). 벡터 / 스칼라(operator/)는 성분마다 나눈다.
Vec3 ClothDivide(const Vec3& value, float divisor) noexcept {
    const float reciprocal = 1.0f / divisor;
    return Vec3(value.x * reciprocal, value.y * reciprocal, value.z * reciprocal);
}

// UE FPBDLongRangeConstraints::ApplyProperties(Dt, 1) — tether 강성은 반복 1로 준비한다(9.6.3절).
constexpr uint32 ClothTetherIterationCount = 1;

// 둘 다 NaN이면 같은 값으로 본다(dirty 판정이 NaN 때문에 매번 참이 되지 않게).
bool ClothSameScaleValue(float a, float b) noexcept {
    return a == b || (a != a && b != b);
}

int32 ClothClampInt(int32 value, int32 low, int32 high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

// 지역 감쇠 상태(UE FPerParticleDampVelocity::UpdatePositionBasedState C++ 갈래 — 9.2.6절 1)다.
// 동적 입자만 센다. 결과는 질량 중심·질량 중심 속도·각속도다.
void ComputeClothLocalDamping(const ClothSolverState& state, const ClothSolverLod& lod,
                              Vec3& outCenter, Vec3& outVelocity, Vec3& outOmega) noexcept {
    const uint32 begin = lod.offset;
    const uint32 end = lod.offset + lod.count;
    Vec3 center(0.0f, 0.0f, 0.0f);
    Vec3 velocity(0.0f, 0.0f, 0.0f);
    float mass = 0.0f;
    for (uint32 i = begin; i < end; ++i) {
        if (state.invM[i] == 0.0f) {
            continue;
        }

        center += state.x[i] * state.m[i];
        velocity += state.v[i] * state.m[i];
        mass += state.m[i];
    }

    if (mass != 0.0f) {
        center = ClothDivide(center, mass);
        velocity = ClothDivide(velocity, mass);
    }

    Vec3 angularMomentum(0.0f, 0.0f, 0.0f);
    float inertia[ClothMatrixSize][ClothMatrixSize] = {};
    for (uint32 i = begin; i < end; ++i) {
        if (state.invM[i] == 0.0f) {
            continue;
        }

        const Vec3 r = state.x[i] - center;
        angularMomentum += Cross(r, state.v[i] * state.m[i]);
        // 외적 행렬 M(UE PMatrix(0, r.z, −r.y, −r.z, 0, r.x, r.y, −r.x, 0))의 MᵀM × m이다. M이
        // 반대칭이라 행·열 순서 규약과 무관하게 칸마다 같은 곱·합 순서다.
        const float cross[ClothMatrixSize][ClothMatrixSize] = {
            {0.0f, r.z, -r.y}, {-r.z, 0.0f, r.x}, {r.y, -r.x, 0.0f}};
        for (usize row = 0; row < ClothMatrixSize; ++row) {
            for (usize column = 0; column < ClothMatrixSize; ++column) {
                const float product = cross[0][row] * cross[0][column] +
                                      cross[1][row] * cross[1][column] +
                                      cross[2][row] * cross[2][column];
                inertia[row][column] += product * state.m[i];
            }
        }
    }

    const float (&a)[ClothMatrixSize][ClothMatrixSize] = inertia;
    const float determinant = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                              a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                              a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    Vec3 omega(0.0f, 0.0f, 0.0f);
    if (!(determinant < ClothInertiaDeterminantThreshold) && math::IsFinite(determinant)) {
        // Ω = I⁻¹ L(UE InverseTransformVector — 행 벡터 L × I⁻¹). UE는 4×4 InverseFast라 float
        // 비트는 다를 수 있다.
        const float reciprocal = 1.0f / determinant;
        const float inverse[ClothMatrixSize][ClothMatrixSize] = {
            {(a[1][1] * a[2][2] - a[1][2] * a[2][1]) * reciprocal,
             (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * reciprocal,
             (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * reciprocal},
            {(a[1][2] * a[2][0] - a[1][0] * a[2][2]) * reciprocal,
             (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * reciprocal,
             (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * reciprocal},
            {(a[1][0] * a[2][1] - a[1][1] * a[2][0]) * reciprocal,
             (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * reciprocal,
             (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * reciprocal}};
        const Vec3& l = angularMomentum;
        omega = Vec3(l.x * inverse[0][0] + l.y * inverse[1][0] + l.z * inverse[2][0],
                     l.x * inverse[0][1] + l.y * inverse[1][1] + l.z * inverse[2][1],
                     l.x * inverse[0][2] + l.y * inverse[1][2] + l.z * inverse[2][2]);
    }

    outCenter = center;
    outVelocity = velocity;
    outOmega = omega;
}

} // namespace

// UE CRT 값과는 마지막 비트가 다를 수 있다(8.1절과 같은 규칙).
float ClothLoge(float value) noexcept {
    return static_cast<float>(deterministic::Log2(static_cast<double>(value)) * ClothLn2);
}

float ClothExp(float value) noexcept {
    return static_cast<float>(deterministic::Exp2(static_cast<double>(value) * ClothLog2E));
}

Vec3 ClothGravity(const ClothConfig& config, const ClothSolverFrame& frame) noexcept {
    const Vec3 gravity = frame.clothGravityOverrideAllowed && config.useGravityOverride
                             ? config.gravity
                             : frame.gravity * config.gravityScale;
    return gravity * frame.gravityMultiplier;
}

uint32 SubstepCount(const ClothSharedConfig& config) noexcept {
    return static_cast<uint32>(config.subdivisionCount > 1 ? config.subdivisionCount : 1);
}

uint32 IterationCount(const ClothSharedConfig& config, float delta,
                      bool timeDependentIterations) noexcept {
    const int32 maxCount = config.maxIterationCount > 1 ? config.maxIterationCount : 1;
    const int32 setCount = ClothClampInt(config.iterationCount, 1, maxCount);
    if (!timeDependentIterations) {
        return static_cast<uint32>(setCount);
    }

    // UE RoundToInt32(x) = floor(x + 0.5)다. delta > 0이라 x + 0.5 > 0이고 정수 변환이 floor다.
    const float rounded = ClothSolverFrequency * delta * static_cast<float>(setCount) + 0.5f;
    if (!(rounded < static_cast<float>(maxCount))) {
        return static_cast<uint32>(maxCount);
    }

    const int32 count = static_cast<int32>(rounded);
    return static_cast<uint32>(count > 1 ? count : 1);
}

void InterpolateAnimation(ClothSolverState& state, const ClothSolverLod& lod,
                          float alpha) noexcept {
    const float oneMinusAlpha = 1.0f - alpha;
    for (uint32 i = lod.offset; i < lod.offset + lod.count; ++i) {
        state.interpolatedAnimPositions[i] =
            alpha * state.animPositions[i] + oneMinusAlpha * state.oldAnimPositions[i];
        state.interpolatedAnimNormals[i] = cloth_math::GetSafeNormal(
            alpha * state.animNormals[i] + oneMinusAlpha * state.oldAnimNormals[i]);
    }
}

void UpdateClothScales(ClothSolverCloth& cloth, const ClothSolverFrame& frame,
                       bool advancing) noexcept {
    cloth.meshScale = frame.meshScale;
    cloth.maxDistanceScale = frame.maxDistanceScale;
    const ClothWeightedValue& tetherScale = cloth.config.tetherScale;
    const bool dirty = !cloth.tetherScaleConfirmed ||
                       !ClothSameScaleValue(cloth.confirmedTetherScale.low, tetherScale.low) ||
                       !ClothSameScaleValue(cloth.confirmedTetherScale.high, tetherScale.high);
    if (dirty) {
        cloth.tetherMeshScale = frame.meshScale;
    }

    // UE ClearDirtyFlags는 진행한 Update 뒤에만 있다. Update(0)은 적용만 하고 dirty를 남기므로,
    // 값을 확정 값으로 되돌려도 다음 진행이 다시 적용하도록 확정을 푼다(9.8.3절).
    if (advancing) {
        cloth.tetherScaleConfirmed = true;
        cloth.confirmedTetherScale = tetherScale;
    } else if (dirty) {
        cloth.tetherScaleConfirmed = false;
    }
}

ClothFictitiousForce MakeClothFictitiousForce(const ClothSolverCloth& cloth) noexcept {
    const Vec3& omega = cloth.fictitiousAngularVelocity;
    ClothFictitiousForce force;
    force.angularVelocity = Vec3d(static_cast<double>(omega.x), static_cast<double>(omega.y),
                                  static_cast<double>(omega.z));
    force.center = cloth.referenceLocation;
    const double tolerance = static_cast<double>(ClothFictitiousTolerance);
    const Vec3d& wide = force.angularVelocity;
    force.enabled = !(math::Abs(wide.x) <= tolerance && math::Abs(wide.y) <= tolerance &&
                      math::Abs(wide.z) <= tolerance);
    return force;
}

ClothPointWind MakeClothPointWind(const ClothSolverState& state,
                                  bool usePointBasedWindModel) noexcept {
    ClothPointWind wind;
    wind.enabled = usePointBasedWindModel;
    // UE WindVelocity * (FReal)25.는 float 벡터의 operator*(FRealSingle)라 float으로 곱한 뒤
    // 넓힌다.
    const Vec3 scaled = state.windVelocity * ClothLegacyWindMultiplier;
    wind.velocity = Vec3d(static_cast<double>(scaled.x), static_cast<double>(scaled.y),
                          static_cast<double>(scaled.z));
    wind.adaptation = state.windAdaptation;
    return wind;
}

Vec3 ClothBaseAcceleration(const ClothSolverState& state, uint32 particle, const Vec3& gravity,
                           const ClothFictitiousForce& fictitious,
                           const ClothPointWind& wind) noexcept {
    // UE 힘 함수(ChaosClothingSimulationSolver.cpp:1645–1690): Forces는 0에서 시작해 원심력을 빼고
    // 점 기반 바람을 더한다.
    Vec3d force(0.0, 0.0, 0.0);
    if (fictitious.enabled) {
        // UE FSolverVec3 − FVec3는 왼쪽 float 형으로 뺀 뒤 넓힌다(Chaos/Vector.h:502–505).
        const Vec3 offset = state.x[particle] - fictitious.center;
        const Vec3d arm(static_cast<double>(offset.x), static_cast<double>(offset.y),
                        static_cast<double>(offset.z));
        const Vec3d& omega = fictitious.angularVelocity;
        force = force - Cross(omega, Cross(omega, arm)) * static_cast<double>(state.m[particle]);
    }

    if (wind.enabled) {
        // 12.2.5절: Δ = W_L − v(double), UE TVector::Normalize(UE_SMALL_NUMBER)가 참일 때만 더한다.
        const Vec3& velocity = state.v[particle];
        const Vec3d delta =
            wind.velocity - Vec3d(static_cast<double>(velocity.x), static_cast<double>(velocity.y),
                                  static_cast<double>(velocity.z));
        const double squareSum = (delta.x * delta.x + delta.y * delta.y) + delta.z * delta.z;
        if (squareSum > static_cast<double>(ClothPointWindNormalizeTolerance)) {
            // UE InvSqrt(double)는 sqrt 뒤 1을 나눈다(UnrealPlatformMathSSE.h:35–44).
            const double scale = 1.0 / math::Sqrt(squareSum);
            const Vec3& normal = state.normals[particle];
            const double dot = ((delta.x * scale) * static_cast<double>(normal.x) +
                                (delta.y * scale) * static_cast<double>(normal.y)) +
                               (delta.z * scale) * static_cast<double>(normal.z);
            // UE FMath::Abs(double)는 fabs다(부호 bit만 지운다 — 12장 머리).
            const double absolute = math::Abs(dot);
            const double product = absolute * static_cast<double>(wind.adaptation);
            // UE FMath::Min(1.f, x) = (1 < x) ? 1 : x다(NaN이면 x).
            const double factor = 1.0 < product ? 1.0 : product;
            force = force + (delta * factor) * static_cast<double>(state.m[particle]);
        }
    }

    const Vec3 narrowed(static_cast<float>(force.x), static_cast<float>(force.y),
                        static_cast<float>(force.z));
    return gravity + narrowed * state.invM[particle];
}

Result<void> AdvanceOneTimeStep(ClothSolverState& state, const ClothSolverCloth& cloth,
                                ClothSolverLod& lod, float dt, uint32 iterationCount) noexcept {
    // 13.6.1절: 값은 실행 중 설정이다. 구속·힘의 있음은 만들 때(데이터 설정) 정했다.
    const ClothConfig& config = cloth.config;
    const uint32 begin = lod.offset;
    const uint32 end = lod.offset + lod.count;

    const float localDamping = config.localDampingCoefficient;
    const bool localDampingEnabled = localDamping > 0.0f;
    Vec3 center(0.0f, 0.0f, 0.0f);
    Vec3 centerVelocity(0.0f, 0.0f, 0.0f);
    Vec3 omega(0.0f, 0.0f, 0.0f);
    if (localDampingEnabled) {
        ComputeClothLocalDamping(state, lod, center, centerVelocity, omega);
    }

    const float damping = ClothClamp(config.dampingCoefficient, 0.0f, 1.0f);
    float dampingPowDt = 1.0f;
    float dampingIntegrated = dt;
    if (damping > 1.0f - ClothDampingFullThreshold) {
        dampingPowDt = 0.0f;
        dampingIntegrated = 0.0f;
    } else if (damping > ClothDampingZeroThreshold) {
        const float logValueByFrequency = ClothLoge(1.0f - damping) * ClothSolverFrequency;
        dampingPowDt = ClothExp(logValueByFrequency * dt);
        dampingIntegrated = (dampingPowDt - 1.0f) / logValueByFrequency;
    }

    // 9.7.4절·10.4.2절·12.2.5절: 동적 입자 가속도는 중력 → 외력(UE legacy가 Update마다 설치하는 힘
    // 함수 — 원심력과 점 기반 바람 × invM, 꺼져 있으면 +0이라 중력 성분 −0이 +0이 된다) → 속도장
    // 차례다.
    const ClothFictitiousForce fictitious = MakeClothFictitiousForce(cloth);
    const ClothPointWind wind = MakeClothPointWind(state, config.usePointBasedWindModel);
    ClothAirInput air;
    air.fluidDensity = cloth.fluidDensity;
    air.clothWind = cloth.windVelocity;
    air.solverWind = state.windVelocity;
    air.pointBasedWindDisablesAerodynamics = state.pointBasedWindDisablesAerodynamics;
    // 9.7절·12.2절: 속도장 힘은 적분 전에 substep 시작 x·v로 모두 계산한다(UE UpdateForces —
    // PreIterationUpdate 맨 앞). 고정 입자의 v는 지난 substep 끝 (p − x) / dt다.
    const ClothVelocityFieldValues fieldValues =
        MakeClothVelocityFieldValues(lod.velocityField, config, air);
    const bool fieldEnabled =
        UpdateVelocityFieldAccelerations(state, lod, fieldValues, cloth.gravity, fictitious, wind);
    const Array<Vec3>& fieldAccelerations = lod.velocityField.accelerations;

    for (uint32 i = begin; i < end; ++i) {
        if (state.invM[i] != 0.0f) {
            const Vec3 acceleration =
                fieldEnabled ? fieldAccelerations[i - begin]
                             : ClothBaseAcceleration(state, i, cloth.gravity, fictitious, wind);
            state.v[i] += acceleration * dt;
            if (localDampingEnabled) {
                const Vec3 r = state.x[i] - center;
                const Vec3 dv =
                    localDamping * (centerVelocity - state.v[i]) + localDamping * Cross(r, omega);
                state.v[i] += dv;
            }

            state.p[i] = state.x[i] + state.v[i] * dampingIntegrated;
            state.v[i] *= dampingPowDt;
        } else {
            state.p[i] = state.interpolatedAnimPositions[i];
            state.v[i] = state.animVelocities[i];
        }
    }

    // 구속 init: 켜진 구속의 강성 표를 이번 dt·반복 수로 준비한다(9.4.4절).
    ClothSpringConstraints& edgeSprings = lod.edgeSprings;
    ClothSpringConstraints& bendingSprings = lod.bendingSprings;
    ClothBendingElements& bendingElements = lod.bendingElements;
    ClothAreaConstraints& areas = lod.areas;
    if (edgeSprings.enabled) {
        PrepareStiffness(edgeSprings.stiffness, config.edgeStiffnessWeighted, dt, iterationCount);
    }

    if (bendingSprings.enabled) {
        PrepareStiffness(bendingSprings.stiffness, config.bendingStiffnessWeighted, dt,
                         iterationCount);
    }

    // 9.5.4절: 굽힘·buckling 강성 표와 buckling 비율을 준비하고 요소마다 buckled를 x로 정한다.
    if (bendingElements.enabled) {
        PrepareStiffness(bendingElements.stiffness, config.bendingStiffnessWeighted, dt,
                         iterationCount);
        PrepareStiffness(bendingElements.bucklingStiffness, config.bucklingStiffnessWeighted, dt,
                         iterationCount);
        bendingElements.bucklingRatio = ClothClamp(config.bucklingRatio, 0.0f, 1.0f);
        InitBendingElements(state, bendingElements);
    }

    if (areas.enabled) {
        PrepareStiffness(areas.stiffness, config.areaStiffnessWeighted, dt, iterationCount);
    }

    // 9.6.7절: anim drive 강성·감쇠 표를 이번 dt·반복 수로 준비한다.
    ClothAnimDriveConstraint& animDrive = lod.animDrive;
    if (animDrive.enabled) {
        PrepareStiffness(animDrive.stiffness, config.animDriveStiffness, dt, iterationCount);
        PrepareStiffness(animDrive.damping, config.animDriveDamping, dt, iterationCount);
    }

    // 12.4.2절·12.5.2절: collision spring init은 anim drive 뒤·구 init 앞이다(x로 해시를 만들고
    // 엉킴 풀기 교차를 분석한 뒤 제약을 찾는다). 교차 수 버퍼 늘리기가 실패하면 이 substep은 엉킴
    // 풀기 없이 진행한다(CXD29).
    ClothCollisionSprings& springs = lod.collisionSprings;
    ClothSelfIntersections& intersections = lod.selfIntersections;
    Result<void> springResult = Result<void>::Success();
    if (springs.enabled) {
        springResult = InitCollisionSprings(state, springs, intersections, lod.offset, lod.count);
    }

    // 12.3.2절: 자기 충돌 구 init은 anim drive 뒤·tether 앞이다(x로 쌍을 찾는다). 강성은 Step마다
    // 설정을 읽는다(UE Animatable). 쌍 목록을 늘리지 못하면 이 substep은 구 규칙 없이 진행한다
    // (CXD26).
    ClothSelfCollisionSpheres& spheres = lod.selfCollisionSpheres;
    const float sphereStiffness = ClothClamp(config.selfCollisionSphereStiffness, 0.0f, 1.0f);
    Result<void> sphereResult = Result<void>::Success();
    if (spheres.enabled) {
        sphereResult = InitSelfCollisionSpheres(state, spheres, sphereStiffness);
        if (!sphereResult) {
            spheres.pairs.Clear();
        }
    }

    // 12.5.9절: 엉킴 풀기 적용은 구 init 뒤·tether 앞이다(윤곽 최소화 목록으로 p를 한 번 민다).
    if (intersections.contourCount != 0) {
        ApplySelfIntersections(state, intersections, state.triangleIntersectionMaxDelta);
    }

    // 9.6.4절: tether는 init 마지막에 강성 표(반복 1)·배율 표를 준비하고 한 번 적용한다.
    ClothTetherConstraints& tethers = lod.tethers;
    if (tethers.enabled) {
        PrepareStiffness(tethers.stiffness, config.tetherStiffness, dt, ClothTetherIterationCount);
        PrepareTetherScale(tethers.scale, config.tetherScale, cloth.tetherMeshScale);
        ApplyTethers(state, lod);
    }

    // 11.4.1절·11.6.1절: useCcd 거짓 천은 입자 충돌 규칙, 참 천은 CCD 규칙이다. 두께는 메시 배율을
    // 곱한다. 형상은 physics asset 형상과 외부 형상이다(11.7.5절).
    const bool collides = cloth.collisionShapes.Size() != 0 || state.externalShapes.Size() != 0;
    const float thickness = config.collisionThickness * cloth.meshScale;

    // 반복마다 구속 규칙 → 충돌 규칙 → 충돌 뒤 규칙(collision spring — 12.4.2절, 자기 충돌 구 —
    // 12.3.2절)이다(9.3절 순서).
    for (uint32 iteration = 0; iteration < iterationCount; ++iteration) {
        if (edgeSprings.enabled) {
            ApplySprings(state, edgeSprings);
        }

        if (bendingSprings.enabled) {
            ApplySprings(state, bendingSprings);
        }

        if (bendingElements.enabled) {
            ApplyBendingElements(state, bendingElements);
        }

        if (areas.enabled) {
            ApplyAreas(state, areas);
        }

        if (lod.maxDistance.enabled) {
            ApplyMaxDistance(state, lod, cloth.meshScale * cloth.maxDistanceScale);
        }

        // 13.6.3절: backstop map이 있고 실행 중 켜기가 참일 때만 건다(UE SetEnabled).
        if (lod.backstop.enabled && cloth.backstopEnabled) {
            ApplyBackstop(state, lod, cloth.meshScale);
        }

        if (animDrive.enabled) {
            ApplyAnimDrive(state, lod, dt);
        }

        if (collides) {
            if (config.useCcd) {
                ApplyClothCcdCollisions(state, cloth, lod, dt, thickness,
                                        config.frictionCoefficient);
            } else {
                ApplyClothCollisions(state, cloth, lod, dt, thickness, config.frictionCoefficient);
            }
        }

        if (springs.constraintCount != 0) {
            ApplyCollisionSprings(state, springs);
        }

        if (spheres.pairs.Size() != 0) {
            ApplySelfCollisionSpheres(state, spheres, sphereStiffness);
        }
    }

    for (uint32 i = begin; i < end; ++i) {
        state.v[i] = (state.p[i] - state.x[i]) / dt;
        state.x[i] = state.p[i];
    }

    if (!springResult) {
        return springResult;
    }

    return sphereResult;
}

} // namespace rocks::cloth_solver
