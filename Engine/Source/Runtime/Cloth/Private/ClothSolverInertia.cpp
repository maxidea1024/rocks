#include "ClothSolverInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

// 기준 공간 변화의 관성 비율·그룹 변환과 시뮬레이션 전
// 변환이다(Docs/Design/ClothSimulation 10.2.4절· 10.2.5절 — UE
// FClothingSimulationSolver::SetReferenceVelocityScale·ApplyPreSimulationTransforms).
namespace rocks::cloth_solver {

namespace {

// UE UE_PI는 float 상수라 double로 넓힌 값과 비교한다(ChaosClothingSimulationSolver.cpp:1174–1177).
constexpr double ClothInertiaPi = static_cast<double>(3.1415926535897932f);
// UE UE_KINDA_SMALL_NUMBER(float 1e-4f)를 double로 넓힌 남는 회전 각 문턱이다(`:1314`).
constexpr double ClothInertiaAngleMinimum = static_cast<double>(1.0e-4f);
// UE GetRotationAxis의 double 길이 문턱이다(GlobalVectorConstants::DoubleSmallLengthThreshold).
constexpr double ClothInertiaAxisMinimum = 1.0e-8;

// UE FMath::Clamp(double)이다(v < low ? low : (v < high ? v : high)).
double ClothInertiaClamp(double value, double low, double high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

// 10.2.4절 2: 관성 비율 c(k)다(UE CalculateClampedVelocityScale — `:1157–1167`).
double ClothInertiaRatio(double solverVelocityScale, float scale, float maxScale) noexcept {
    const double combined = solverVelocityScale * static_cast<double>(scale);
    const double maximum = static_cast<double>(maxScale);
    const double limit = 1.0 <= maximum ? 1.0 : maximum;
    if (combined <= limit) {
        return combined;
    }

    return ClothInertiaClamp(solverVelocityScale, 0.0, 1.0) *
           ClothInertiaClamp(static_cast<double>(scale), 0.0, maximum);
}

// UE FQuat::GetRotationAxis(double, SSE 갈래 VectorNormalizeSafe)다. 제곱합은 SSE2 VectorDot4
// 차례((x² + z²) + y²)이고 1e-8보다 작으면 (1, 0, 0)이다.
Vec3d ClothInertiaRotationAxis(const Quatd& rotation) noexcept {
    const double squareSum =
        (rotation.x * rotation.x + rotation.z * rotation.z) + rotation.y * rotation.y;
    if (!(squareSum >= ClothInertiaAxisMinimum)) {
        return Vec3d(1.0, 0.0, 0.0);
    }

    const double inverseLength = 1.0 / math::Sqrt(squareSum);
    return Vec3d(inverseLength * rotation.x, inverseLength * rotation.y,
                 inverseLength * rotation.z);
}

// UE FQuat::GetAngle = 2 × FMath::Acos(w)다(Acos는 [−1, 1]로 자른다).
double ClothInertiaRotationAngle(const Quatd& rotation) noexcept {
    return 2.0 * deterministic::Acos(ClothInertiaClamp(rotation.w, -1.0, 1.0));
}

// UE FQuat(Axis, Angle)이다(half = 0.5 × angle, 근사 없는 sin·cos).
Quatd ClothInertiaAxisAngle(const Vec3d& axis, double angle) noexcept {
    const double half = 0.5 * angle;
    const double sine = deterministic::Sin(half);
    return Quatd(sine * axis.x, sine * axis.y, sine * axis.z, deterministic::Cos(half));
}

// UE FTransform::Inverse(scale 1)다: 회전 = Inverse(q), 이동 = −(그 회전.RotateVector(1 × t)) —
// 돌린 뒤 부호를 바꾼다(TransformVectorized.h:1441–1451).
Transform3d ClothInertiaInverse(const Transform3d& transform) noexcept {
    const Quatd rotation = transform.rotation.Conjugate();
    return Transform3d(rotation, -rotation.RotateVector(transform.translation),
                       Vec3d(1.0, 1.0, 1.0));
}

// UE FMath::Sign(double)이다(> 0이면 1, < 0이면 −1, 아니면 0).
double ClothInertiaSign(double value) noexcept {
    return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0);
}

// 자르기 값이 켜져 있는가다(FLT_MAX가 아니고 ≥ 0 — `:1240, 1252`).
bool ClothInertiaClampActive(float maximum) noexcept {
    return maximum != NumericLimits<float>::Max() && maximum >= 0.0f;
}

// 성분 하나라도 FLT_MAX가 아닌가다(UE TVec3 != (FLT_MAX 셋) — `:1220, 1249`).
bool ClothInertiaAnyLimited(const Vec3& maximum) noexcept {
    const float none = NumericLimits<float>::Max();
    return maximum.x != none || maximum.y != none || maximum.z != none;
}

// 10.3.2절 2: 성분 하나의 선가속도 자르기다. 한계 = double(float(maxA × dt)) × s다.
double ClothInertiaAccelerationClamp(double velocity, double oldVelocity, float maximum,
                                     float deltaTime, double scale) noexcept {
    if (!ClothInertiaClampActive(maximum)) {
        return velocity;
    }

    const double change = velocity - oldVelocity;
    const double limit = static_cast<double>(maximum * deltaTime) * scale;
    return math::Abs(change) > limit ? oldVelocity + ClothInertiaSign(change) * limit : velocity;
}

// 10.3.2절 3: 성분 하나의 선속도 자르기다. 한계 = double(maxV) × s다.
double ClothInertiaVelocityClamp(double velocity, float maximum, double scale) noexcept {
    if (!ClothInertiaClampActive(maximum)) {
        return velocity;
    }

    const double limit = static_cast<double>(maximum) * scale;
    return math::Abs(velocity) > limit ? ClothInertiaSign(velocity) * limit : velocity;
}

// UE FMath::Min(double)이다(일반 템플릿 a < b ? a : b — GenericPlatformMath.h:966–972).
double ClothInertiaMinDouble(double a, double b) noexcept {
    return a < b ? a : b;
}

Vec3 ClothInertiaNarrow(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// UE FMath::Min(float)이다(a < b ? a : b).
float ClothInertiaMin(float a, float b) noexcept {
    return a < b ? a : b;
}

// 10.3.1절: 켜진 설정 값, 아니면 FLT_MAX다.
float ClothInertiaEnabled(bool enabled, float value) noexcept {
    return enabled ? value : NumericLimits<float>::Max();
}

} // namespace

void SetReferenceClamps(const ClothConfig& config, const ClothSolverFrame& frame,
                        ClothReferenceMotion& motion) noexcept {
    const bool linearVelocity = config.enableLinearVelocityClamping;
    const bool linearAcceleration = config.enableLinearAccelerationClamping;
    motion.maxLinearVelocity =
        Vec3(ClothInertiaEnabled(linearVelocity, config.maxLinearVelocity.x),
             ClothInertiaEnabled(linearVelocity, config.maxLinearVelocity.y),
             ClothInertiaEnabled(linearVelocity, config.maxLinearVelocity.z));
    motion.maxLinearAcceleration =
        Vec3(ClothInertiaEnabled(linearAcceleration, config.maxLinearAcceleration.x),
             ClothInertiaEnabled(linearAcceleration, config.maxLinearAcceleration.y),
             ClothInertiaEnabled(linearAcceleration, config.maxLinearAcceleration.z));
    motion.maxAngularVelocity =
        ClothInertiaEnabled(config.enableAngularVelocityClamping, config.maxAngularVelocity);
    motion.maxAngularAcceleration = ClothInertiaEnabled(config.enableAngularAccelerationClamping,
                                                        config.maxAngularAcceleration);
    // 전역 상한(> 0)은 성분마다 작은 쪽이다(UE ComponentwiseMin·FMath::Min — `:1145–1149`).
    const float globalLinearVelocity = frame.globalMaxLinearVelocity;
    if (globalLinearVelocity > 0.0f) {
        motion.maxLinearVelocity =
            Vec3(ClothInertiaMin(motion.maxLinearVelocity.x, globalLinearVelocity),
                 ClothInertiaMin(motion.maxLinearVelocity.y, globalLinearVelocity),
                 ClothInertiaMin(motion.maxLinearVelocity.z, globalLinearVelocity));
    }

    const float globalLinearAcceleration = frame.globalMaxLinearAcceleration;
    if (globalLinearAcceleration > 0.0f) {
        motion.maxLinearAcceleration =
            Vec3(ClothInertiaMin(motion.maxLinearAcceleration.x, globalLinearAcceleration),
                 ClothInertiaMin(motion.maxLinearAcceleration.y, globalLinearAcceleration),
                 ClothInertiaMin(motion.maxLinearAcceleration.z, globalLinearAcceleration));
    }

    if (frame.globalMaxAngularVelocity > 0.0f) {
        motion.maxAngularVelocity =
            ClothInertiaMin(motion.maxAngularVelocity, frame.globalMaxAngularVelocity);
    }

    if (frame.globalMaxAngularAcceleration > 0.0f) {
        motion.maxAngularAcceleration =
            ClothInertiaMin(motion.maxAngularAcceleration, frame.globalMaxAngularAcceleration);
    }
}

void SetReferenceVelocityScale(const ClothSolverState& state, ClothSolverCloth& cloth,
                               const Transform3d& oldReference,
                               const ClothReferenceMotion& motion) noexcept {
    const Transform3d& reference = cloth.referenceSpace;
    const Quatd& componentRotation = state.componentRotation;
    const double inverseScale = 1.0 / state.solverScale;
    // 1: 지난 기준 공간을 solver 공간으로(이동만 −L_old 뒤 × 1/s — `:1146–1150`).
    Transform3d oldLocal = oldReference;
    oldLocal.translation = oldLocal.translation + (-state.oldSolverOrigin);
    oldLocal.translation = oldLocal.translation * inverseScale;
    oldLocal.scale = Vec3d(1.0, 1.0, 1.0);

    // 3·4: 전체 이동·회전(`:1170–1179`).
    const Quatd oldInverse = oldReference.rotation.Conjugate();
    const Vec3d worldDelta = reference.translation - oldReference.translation;
    const Quatd fullDeltaRotation = oldInverse * reference.rotation;
    double fullAngle = ClothInertiaRotationAngle(fullDeltaRotation);
    const Vec3d fullAxis = ClothInertiaRotationAxis(fullDeltaRotation);
    if (fullAngle > ClothInertiaPi) {
        fullAngle -= 2.0 * ClothInertiaPi;
    }

    const Vec3d fullRotation = fullAxis * fullAngle;

    // 5: 공간 → 지난 기준 회전과 공간 이동(`:1181–1199`).
    Quatd spaceToOld = Quatd::Identity();
    Vec3d spaceDelta = oldInverse.RotateVector(worldDelta);
    if (motion.space == ClothSimulationSpace::WorldSpace) {
        spaceToOld = oldInverse;
        spaceDelta = worldDelta;
    } else if (motion.space == ClothSimulationSpace::ComponentSpace) {
        spaceToOld = oldInverse * componentRotation;
        spaceDelta = componentRotation.UnrotateVector(worldDelta);
    }

    // 6: 선·각 비율(`:1201–1211`).
    const double solverVelocityScale = state.velocityScale;
    const Vec3d linearRatio(
        ClothInertiaRatio(solverVelocityScale, motion.linearScale.x, motion.maxVelocityScale),
        ClothInertiaRatio(solverVelocityScale, motion.linearScale.y, motion.maxVelocityScale),
        ClothInertiaRatio(solverVelocityScale, motion.linearScale.z, motion.maxVelocityScale));
    Vec3d appliedTranslation = linearRatio * spaceDelta;
    const double angularRatio =
        ClothInertiaRatio(solverVelocityScale, motion.angularScale, motion.maxVelocityScale);
    Vec3d appliedRotation = fullRotation * angularRatio;

    // 7: 진행 시간이 있으면 적용 속도를 자르고 보관한다(10.3.2절 — `:1214–1308`).
    const float deltaTime = state.deltaTime;
    if (deltaTime > 0.0f) {
        const double dt = static_cast<double>(deltaTime);
        const double scale = state.solverScale;
        Vec3d linearVelocity = appliedTranslation / dt;
        Vec3d angularVelocity = appliedRotation / dt;
        // 2: 선가속도 — 지난 보관 속도를 이 공간으로 돌린 값에서 출발한다.
        const Vec3& maxAcceleration = motion.maxLinearAcceleration;
        if (ClothInertiaAnyLimited(maxAcceleration)) {
            const Vec3d& stored = cloth.appliedLinearVelocity;
            Vec3d oldVelocity = oldInverse.RotateVector(stored);
            if (motion.space == ClothSimulationSpace::WorldSpace) {
                oldVelocity = stored;
            } else if (motion.space == ClothSimulationSpace::ComponentSpace) {
                oldVelocity = componentRotation.UnrotateVector(stored);
            }

            linearVelocity =
                Vec3d(ClothInertiaAccelerationClamp(linearVelocity.x, oldVelocity.x,
                                                    maxAcceleration.x, deltaTime, scale),
                      ClothInertiaAccelerationClamp(linearVelocity.y, oldVelocity.y,
                                                    maxAcceleration.y, deltaTime, scale),
                      ClothInertiaAccelerationClamp(linearVelocity.z, oldVelocity.z,
                                                    maxAcceleration.z, deltaTime, scale));
        }

        // 3: 선속도.
        const Vec3& maxVelocity = motion.maxLinearVelocity;
        if (ClothInertiaAnyLimited(maxVelocity)) {
            linearVelocity =
                Vec3d(ClothInertiaVelocityClamp(linearVelocity.x, maxVelocity.x, scale),
                      ClothInertiaVelocityClamp(linearVelocity.y, maxVelocity.y, scale),
                      ClothInertiaVelocityClamp(linearVelocity.z, maxVelocity.z, scale));
        }

        // 4: 보관(월드로 돌린다).
        if (motion.space == ClothSimulationSpace::WorldSpace) {
            cloth.appliedLinearVelocity = linearVelocity;
        } else if (motion.space == ClothSimulationSpace::ComponentSpace) {
            cloth.appliedLinearVelocity = componentRotation.RotateVector(linearVelocity);
        } else {
            cloth.appliedLinearVelocity = oldReference.rotation.RotateVector(linearVelocity);
        }

        appliedTranslation = linearVelocity * dt;
        // 6: 각가속도 — 지난 보관 각속도(지난 기준 공간 값)에서 차이 방향으로 t만큼만 간다.
        const float maxAngularAcceleration = motion.maxAngularAcceleration;
        if (ClothInertiaClampActive(maxAngularAcceleration)) {
            const Vec3d oldAngularVelocity = cloth.appliedAngularVelocity;
            const Vec3d change = angularVelocity - oldAngularVelocity;
            const double lengthSquared = change.LengthSquared();
            const float limit = maxAngularAcceleration * deltaTime;
            if (lengthSquared > static_cast<double>(limit * limit)) {
                const double factor =
                    static_cast<double>(limit) * (1.0 / math::Sqrt(lengthSquared));
                angularVelocity = oldAngularVelocity + change * factor;
            }
        }

        // 7: 각속도.
        const float maxAngularVelocity = motion.maxAngularVelocity;
        if (ClothInertiaClampActive(maxAngularVelocity)) {
            const double lengthSquared = angularVelocity.LengthSquared();
            if (lengthSquared > static_cast<double>(maxAngularVelocity * maxAngularVelocity)) {
                angularVelocity = angularVelocity * (static_cast<double>(maxAngularVelocity) *
                                                     (1.0 / math::Sqrt(lengthSquared)));
            }
        }

        // 8: 각속도는 공간 변환 없이 보관한다.
        cloth.appliedAngularVelocity = angularVelocity;
        appliedRotation = angularVelocity * dt;
    }

    // 8: 남는 변화(`:1310–1317`).
    const Vec3d deltaPosition =
        spaceToOld.RotateVector((spaceDelta - appliedTranslation) * inverseScale);
    const Vec3d deltaRotation = fullRotation - appliedRotation;
    const double deltaAngle = deltaRotation.Length();
    const Vec3d deltaAxis =
        deltaAngle > ClothInertiaAngleMinimum ? deltaRotation / deltaAngle : Vec3d(1.0, 0.0, 0.0);
    const Transform3d deltaTransform(ClothInertiaAxisAngle(deltaAxis, deltaAngle), deltaPosition,
                                     Vec3d(1.0, 1.0, 1.0));

    // 9·10: G = O⁻¹ × (ΔP, q) × O를 float로 좁힌다(`:1320–1323`).
    const Transform3d group = Transform3d::MultiplyDiscardShear(
        Transform3d::MultiplyDiscardShear(ClothInertiaInverse(oldLocal), deltaTransform), oldLocal);
    cloth.groupRotation =
        Quat(static_cast<float>(group.rotation.x), static_cast<float>(group.rotation.y),
             static_cast<float>(group.rotation.z), static_cast<float>(group.rotation.w));
    cloth.groupTranslation =
        Vec3(static_cast<float>(group.translation.x), static_cast<float>(group.translation.y),
             static_cast<float>(group.translation.z));

    // 10.4.1절: 가상 힘 값(`:1326–1349`). 배율은 모델 None이면 0, 아니면 min(2, f)다(legacy).
    // 회전 변위는 새 기준 회전으로 돌린다(TransformVector, scale 1).
    const ClothFictitiousForces model = motion.fictitiousModel;
    const double fictitiousScale =
        model == ClothFictitiousForces::None
            ? 0.0
            : ClothInertiaMinDouble(2.0, static_cast<double>(motion.fictitiousAngularScale));
    Vec3d displacement(0.0, 0.0, 0.0);
    if (model == ClothFictitiousForces::Legacy) {
        displacement = reference.rotation.RotateVector(deltaRotation) * fictitiousScale;
    } else if (model == ClothFictitiousForces::AppliedScale) {
        displacement = reference.rotation.RotateVector(appliedRotation) * fictitiousScale;
    } else if (model == ClothFictitiousForces::FullScale) {
        displacement = reference.rotation.RotateVector(fullRotation) * fictitiousScale;
    }

    // float 벡터를 float dt로 성분마다 나눈다(Chaos FSolverVec3 / FSolverReal).
    cloth.fictitiousAngularVelocity =
        deltaTime > 0.0f ? ClothInertiaNarrow(displacement) / deltaTime : Vec3(0.0f, 0.0f, 0.0f);
    cloth.referenceLocation =
        ClothInertiaNarrow((reference.translation - state.solverOrigin) * inverseScale);
}

void ApplyPreSimulationTransforms(ClothSolverState& state, float maxRelativeVelocity) noexcept {
    // ΔL = float((L − L_old) / s)다(성분 나눗셈 — `:1699`).
    const Vec3d originDelta = (state.solverOrigin - state.oldSolverOrigin) / state.solverScale;
    const Vec3 deltaLocation(static_cast<float>(originDelta.x), static_cast<float>(originDelta.y),
                             static_cast<float>(originDelta.z));
    // UE는 상한이 꺼져 있으면 FLT_MAX와 비교한다(`:1701`).
    const float maxVelocitySquared = maxRelativeVelocity > 0.0f
                                         ? maxRelativeVelocity * maxRelativeVelocity
                                         : NumericLimits<float>::Max();
    const float deltaTime = state.deltaTime;
    for (ClothSolverCloth& cloth : state.cloths) {
        if (cloth.activeLod == ClothNoLod) {
            continue;
        }

        const ClothSolverLod& lod = cloth.lods[static_cast<usize>(cloth.activeLod)];
        const Quat& rotation = cloth.groupRotation;
        const Vec3& translation = cloth.groupTranslation;
        for (uint32 i = lod.offset; i < lod.offset + lod.count; ++i) {
            const Vec3 position = rotation.RotateVector(state.x[i]) + translation - deltaLocation;
            state.x[i] = position;
            state.p[i] = position;
            state.v[i] = rotation.RotateVector(state.v[i]);
            state.oldAnimPositions[i] =
                rotation.RotateVector(state.oldAnimPositions[i]) + translation - deltaLocation;
            // dt 0(LOD가 바뀐 delta 0 Step)이면 UE처럼 0으로 나누지 않는다(10.2.5절).
            if (!(deltaTime > 0.0f)) {
                continue;
            }

            state.animVelocities[i] =
                (state.animPositions[i] - state.oldAnimPositions[i]) / deltaTime;
            const Vec3 relative = state.v[i] - state.animVelocities[i];
            const float relativeSquared = relative.LengthSquared();
            if (relativeSquared > maxVelocitySquared) {
                state.v[i] = state.animVelocities[i] +
                             relative * math::Sqrt(maxVelocitySquared / relativeSquared);
            }
        }

        // 11.3.5절: 입자 다음에 충돌 입자를 옮긴다(UE :1897–1916 — 서로의 값을 읽지 않는다).
        ApplyCollisionPreSimulationTransforms(cloth, deltaLocation);
    }
}

} // namespace rocks::cloth_solver
