#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

#include "ClothSolverInternal.h"

// 충돌 입자 상태다(Docs/Design/ClothSimulation 11.3절 — UE FClothingSimulationCollider::FLODData::
// Update, FClothingSimulationSolver ResetCollisionStartPose·충돌 시뮬레이션 전 변환·충돌 kinematic
// 갱신 함수).
namespace rocks::cloth_solver {

namespace {

// UE Slerp의 선형 갈래 문턱(0.9999)·GetNormalized·GetRotationAxis 길이 문턱(1e-8f)이다.
constexpr float ClothCollisionSlerpLinearCosine = 0.9999f;
constexpr float ClothCollisionSmallLength = 1.0e-8f;

const Vec3 ClothCollisionUnitScale{1.0f, 1.0f, 1.0f};

// UE FMath::Acos(float) = acosf(clamp(v, −1, 1))다. acos는 double deterministic 값을
// 좁힌다(11.3.7절).
float ClothCollisionAcos(float value) noexcept {
    const float clamped = value < -1.0f ? -1.0f : (value < 1.0f ? value : 1.0f);
    return static_cast<float>(deterministic::Acos(static_cast<double>(clamped)));
}

float ClothCollisionSin(float value) noexcept {
    return static_cast<float>(deterministic::Sin(static_cast<double>(value)));
}

// UE FQuat4f::GetRotationAxis(SSE 갈래 VectorNormalizeSafe)다. 제곱합은 (x² + y²) + z²다.
Vec3 ClothCollisionRotationAxis(const Quat& rotation) noexcept {
    const float squareSum =
        (rotation.x * rotation.x + rotation.y * rotation.y) + rotation.z * rotation.z;
    if (!(squareSum >= ClothCollisionSmallLength)) {
        return Vec3(1.0f, 0.0f, 0.0f);
    }

    const float inverseLength = 1.0f / math::Sqrt(squareSum);
    return Vec3(inverseLength * rotation.x, inverseLength * rotation.y, inverseLength * rotation.z);
}

void ClothCollisionSwap(Array<Transform3f>& a, Array<Transform3f>& b) noexcept {
    Array<Transform3f> held = Move(a);
    a = Move(b);
    b = Move(held);
}

template <typename Element>
Result<void> ClothCollisionFill(Array<Element>& values, usize count,
                                const Element& value) noexcept {
    values.Clear();
    if (auto reserved = values.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        if (auto pushed = values.TryPushBack(value); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Quat ClothCollisionSlerp(const Quat& from, const Quat& to, float alpha) noexcept {
    float cosine = ((from.x * to.x + from.y * to.y) + from.z * to.z) + from.w * to.w;
    // UE FloatSelect(c, 1, −1)이다(c ≥ 0이면 1).
    const float sign = cosine >= 0.0f ? 1.0f : -1.0f;
    cosine *= sign;
    float scaleFrom = 1.0f - alpha;
    float scaleTo = alpha * sign;
    if (cosine < ClothCollisionSlerpLinearCosine) {
        const float omega = ClothCollisionAcos(cosine);
        const float inverseSine = 1.0f / ClothCollisionSin(omega);
        scaleFrom = ClothCollisionSin(scaleFrom * omega) * inverseSine;
        scaleTo = ClothCollisionSin(scaleTo * omega) * inverseSine;
    }

    const Quat blended(scaleFrom * from.x + scaleTo * to.x, scaleFrom * from.y + scaleTo * to.y,
                       scaleFrom * from.z + scaleTo * to.z, scaleFrom * from.w + scaleTo * to.w);
    // UE GetNormalized(SSE): 제곱합 (x² + y²) + (z² + w²)가 1e-8f 이상이면 1/√ 곱, 아니면 항등이다.
    const float squareSum = (blended.x * blended.x + blended.y * blended.y) +
                            (blended.z * blended.z + blended.w * blended.w);
    if (!(squareSum >= ClothCollisionSmallLength)) {
        return Quat::Identity();
    }

    const float inverseLength = 1.0f / math::Sqrt(squareSum);
    return Quat(inverseLength * blended.x, inverseLength * blended.y, inverseLength * blended.z,
                inverseLength * blended.w);
}

Result<void> InitClothCollisionParticles(ClothSolverCloth& cloth) noexcept {
    ClothCollisionParticles& particles = cloth.collisionParticles;
    const usize count = cloth.collisionShapes.Size();
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    if (auto filled = ClothCollisionFill(particles.transforms, count, Transform3f::Identity());
        !filled) {
        return filled;
    }

    if (auto filled = ClothCollisionFill(particles.oldTransforms, count, Transform3f::Identity());
        !filled) {
        return filled;
    }

    if (auto filled =
            ClothCollisionFill(particles.lastSubframeTransforms, count, Transform3f::Identity());
        !filled) {
        return filled;
    }

    if (auto filled = ClothCollisionFill(particles.x, count, zero); !filled) {
        return filled;
    }

    if (auto filled = ClothCollisionFill(particles.r, count, Quat::Identity()); !filled) {
        return filled;
    }

    if (auto filled = ClothCollisionFill(particles.v, count, zero); !filled) {
        return filled;
    }

    return ClothCollisionFill(particles.w, count, zero);
}

bool ValidCollisionBones(const ClothSolverCloth& cloth, const ClothSolverFrame& frame) noexcept {
    for (const ClothCollisionShape& shape : cloth.collisionShapes) {
        if (shape.bone >= 0 && static_cast<usize>(shape.bone) < frame.boneTransforms.Size() &&
            !frame.boneTransforms[static_cast<usize>(shape.bone)].IsValid()) {
            return false;
        }
    }

    return true;
}

void UpdateCollisionTransforms(ClothSolverCloth& cloth, const ClothSolverFrame& frame,
                               const Transform3f& componentToSolver) noexcept {
    ClothCollisionParticles& particles = cloth.collisionParticles;
    ClothCollisionSwap(particles.oldTransforms, particles.transforms);
    for (usize index = 0; index < cloth.collisionShapes.Size(); ++index) {
        const ClothCollisionShape& shape = cloth.collisionShapes[index];
        const Transform3f base(shape.baseRotation, shape.baseTranslation, ClothCollisionUnitScale);
        const int32 bone = shape.bone;
        if (bone >= 0 && static_cast<usize>(bone) < frame.boneTransforms.Size()) {
            const Transform3f boned = Transform3f::MultiplyDiscardShear(
                base, frame.boneTransforms[static_cast<usize>(bone)]);
            particles.transforms[index] =
                Transform3f::MultiplyDiscardShear(boned, componentToSolver);
        } else {
            particles.transforms[index] =
                Transform3f::MultiplyDiscardShear(base, componentToSolver);
        }
    }
}

void ResetCollisionStartPose(ClothSolverCloth& cloth) noexcept {
    ClothCollisionParticles& particles = cloth.collisionParticles;
    for (usize index = 0; index < particles.transforms.Size(); ++index) {
        const Transform3f& current = particles.transforms[index];
        particles.oldTransforms[index] = current;
        particles.x[index] = current.translation;
        particles.r[index] = current.rotation;
        particles.lastSubframeTransforms[index] = current;
    }
}

void ApplyCollisionPreSimulationTransforms(ClothSolverCloth& cloth,
                                           const Vec3& deltaLocation) noexcept {
    ClothCollisionParticles& particles = cloth.collisionParticles;
    const Transform3f group(cloth.groupRotation, cloth.groupTranslation, ClothCollisionUnitScale);
    for (usize index = 0; index < particles.oldTransforms.Size(); ++index) {
        Transform3f& old = particles.oldTransforms[index];
        old = Transform3f::MultiplyDiscardShear(old, group);
        old.translation = old.translation + (-deltaLocation);
        particles.x[index] = old.translation;
        particles.r[index] = old.rotation;
    }
}

void UpdateCollisionKinematics(ClothSolverCloth& cloth, float alpha, float deltaTime) noexcept {
    ClothCollisionParticles& particles = cloth.collisionParticles;
    const float oldWeight = 1.0f - alpha;
    for (usize index = 0; index < particles.transforms.Size(); ++index) {
        particles.lastSubframeTransforms[index] =
            Transform3f(particles.r[index], particles.x[index], ClothCollisionUnitScale);
        const Transform3f& current = particles.transforms[index];
        const Transform3f& old = particles.oldTransforms[index];
        const Vec3 position = current.translation * alpha + old.translation * oldWeight;
        particles.v[index] = (position - particles.x[index]) / deltaTime;
        particles.x[index] = position;
        const Quat rotation = ClothCollisionSlerp(old.rotation, current.rotation, alpha);
        const Quat delta = rotation * particles.r[index].Conjugate();
        const float angle = 2.0f * ClothCollisionAcos(delta.w);
        particles.w[index] = (ClothCollisionRotationAxis(delta) * angle) / deltaTime;
        particles.r[index] = rotation;
    }
}

} // namespace rocks::cloth_solver
