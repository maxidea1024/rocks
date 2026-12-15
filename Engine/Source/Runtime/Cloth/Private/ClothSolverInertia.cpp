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

} // namespace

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

    // 7: 진행 시간이 있으면 적용 속도를 보관한다(자르기는 CX4b — `:1214–1308`).
    const float deltaTime = state.deltaTime;
    if (deltaTime > 0.0f) {
        const double dt = static_cast<double>(deltaTime);
        const Vec3d linearVelocity = appliedTranslation / dt;
        const Vec3d angularVelocity = appliedRotation / dt;
        if (motion.space == ClothSimulationSpace::WorldSpace) {
            cloth.appliedLinearVelocity = linearVelocity;
        } else if (motion.space == ClothSimulationSpace::ComponentSpace) {
            cloth.appliedLinearVelocity = componentRotation.RotateVector(linearVelocity);
        } else {
            cloth.appliedLinearVelocity = oldReference.rotation.RotateVector(linearVelocity);
        }

        appliedTranslation = linearVelocity * dt;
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
    for (const ClothSolverCloth& cloth : state.cloths) {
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
    }
}

} // namespace rocks::cloth_solver
