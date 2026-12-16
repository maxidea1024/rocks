#include <Core/Assert.h>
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
// 마찰을 켜는 계수 문턱이다(UE PerGroupFriction > UE_KINDA_SMALL_NUMBER — 11.4.1절).
constexpr float ClothCollisionFrictionMinimum = 1.0e-4f;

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

namespace {

// 입자 상태 일곱 배열을 count개로 다시 채운다(변환 항등, X 0, R 항등, V·W 0). 용량이 count
// 이상이면 실패하지 않는다.
Result<void> ClothCollisionFillParticles(ClothCollisionParticles& particles, usize count) noexcept {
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

// 11.3.3절: 형상마다 (기준 × 본) × C, 본이 범위 밖이면 기준 × C다.
void ClothCollisionTransforms(const Array<ClothCollisionShape>& shapes,
                              ClothCollisionParticles& particles, const ClothSolverFrame& frame,
                              const Transform3f& componentToSolver) noexcept {
    ClothCollisionSwap(particles.oldTransforms, particles.transforms);
    for (usize index = 0; index < shapes.Size(); ++index) {
        const ClothCollisionShape& shape = shapes[index];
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

void ClothCollisionStartPose(ClothCollisionParticles& particles) noexcept {
    for (usize index = 0; index < particles.transforms.Size(); ++index) {
        const Transform3f& current = particles.transforms[index];
        particles.oldTransforms[index] = current;
        particles.x[index] = current.translation;
        particles.r[index] = current.rotation;
        particles.lastSubframeTransforms[index] = current;
    }
}

void ClothCollisionPreSimulation(ClothCollisionParticles& particles, const Transform3f& group,
                                 const Vec3& deltaLocation) noexcept {
    for (usize index = 0; index < particles.oldTransforms.Size(); ++index) {
        Transform3f& old = particles.oldTransforms[index];
        old = Transform3f::MultiplyDiscardShear(old, group);
        old.translation = old.translation + (-deltaLocation);
        particles.x[index] = old.translation;
        particles.r[index] = old.rotation;
    }
}

void ClothCollisionKinematics(ClothCollisionParticles& particles, float alpha,
                              float deltaTime) noexcept {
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

// 11.4.4절: 형상 범위 하나를 활성 LOD 입자에 차례로 건다. 입자는 자기 x·p만 읽고 쓰므로 범위마다
// 모든 입자를 돌아도 입자마다의 형상 차례가 같다(11.7.5절).
void ClothCollisionApplyRange(ClothSolverState& state, const Array<ClothCollisionShape>& shapes,
                              const Array<cloth_convex::ClothConvexFaces>& convexes,
                              const ClothCollisionParticles& particles, const ClothSolverLod& lod,
                              float dt, float thickness, float friction) noexcept {
    const bool withFriction = friction > ClothCollisionFrictionMinimum;
    for (uint32 i = lod.offset; i < lod.offset + lod.count; ++i) {
        if (state.invM[i] == 0.0f) {
            continue;
        }

        for (usize j = 0; j < shapes.Size(); ++j) {
            const ClothCollisionShape& shape = shapes[j];
            const cloth_convex::ClothConvexFaces* convex =
                shape.convex >= 0 ? &convexes[static_cast<usize>(shape.convex)] : nullptr;
            const Quat& rotation = particles.r[j];
            const Vec3& origin = particles.x[j];
            const Vec3 local = rotation.UnrotateVector(state.p[i] - origin);
            Vec3d normal;
            const float phi = static_cast<float>(
                ClothCollisionPhi(shape,
                                  Vec3d(static_cast<double>(local.x), static_cast<double>(local.y),
                                        static_cast<double>(local.z)),
                                  normal, convex));
            const float penetration = thickness - phi;
            if (!(penetration > 0.0f)) {
                continue;
            }

            const Vec3 normalWorld = rotation.RotateVector(Vec3(static_cast<float>(normal.x),
                                                                static_cast<float>(normal.y),
                                                                static_cast<float>(normal.z)));
            state.p[i] = state.p[i] + normalWorld * penetration;
            if (!withFriction) {
                continue;
            }

            // 11.4.4절 7: 빠른 위치 기반 마찰이다(UE bFastPositionBasedFriction).
            const Vec3 toPoint = state.p[i] - origin;
            const Vec3& angular = particles.w[j];
            const Vec3 spin(angular.y * toPoint.z - angular.z * toPoint.y,
                            angular.z * toPoint.x - angular.x * toPoint.z,
                            angular.x * toPoint.y - angular.y * toPoint.x);
            const Vec3 displacement = (state.p[i] - state.x[i]) - (particles.v[j] + spin) * dt;
            const float along = displacement.x * normalWorld.x + displacement.y * normalWorld.y +
                                displacement.z * normalWorld.z;
            const Vec3 tangent = displacement - normalWorld * along;
            const float length =
                math::Sqrt(tangent.x * tangent.x + tangent.y * tangent.y + tangent.z * tangent.z);
            if (length >= ClothCollisionSmallLength) {
                const float limit = penetration * friction;
                const float correction = limit <= length ? limit : length;
                state.p[i] = state.p[i] - tangent * (correction / length);
            }
        }
    }
}

} // namespace

Result<void> InitClothCollisionParticles(ClothSolverCloth& cloth) noexcept {
    return ClothCollisionFillParticles(cloth.collisionParticles, cloth.collisionShapes.Size());
}

Result<void> ReserveClothExternalParticles(ClothSolverCloth& cloth, usize count) noexcept {
    ClothCollisionParticles& particles = cloth.externalParticles;
    Array<Transform3f>* const transforms[] = {&particles.transforms, &particles.oldTransforms,
                                              &particles.lastSubframeTransforms};
    for (Array<Transform3f>* values : transforms) {
        if (auto reserved = values->TryReserve(count); !reserved) {
            return reserved;
        }
    }

    Array<Vec3>* const vectors[] = {&particles.x, &particles.v, &particles.w};
    for (Array<Vec3>* values : vectors) {
        if (auto reserved = values->TryReserve(count); !reserved) {
            return reserved;
        }
    }

    return particles.r.TryReserve(count);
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
    ClothCollisionTransforms(cloth.collisionShapes, cloth.collisionParticles, frame,
                             componentToSolver);
}

void UpdateExternalCollisions(ClothSolverCloth& cloth,
                              const Array<ClothCollisionShape>& externalShapes,
                              const ClothSolverFrame& frame,
                              const Transform3f& componentToSolver) noexcept {
    // 11.7.3절 바뀜: 외부 형상 수가 입자 수와 다르거나 이 천 뒤에 AddCloth가 있었다.
    ClothCollisionParticles& particles = cloth.externalParticles;
    const bool changed =
        cloth.externalRangeReset || particles.transforms.Size() != externalShapes.Size();
    if (changed) {
        // 용량은 Step이 상태를 바꾸기 전에 잡았다(ReserveClothExternalParticles).
        const auto filled = ClothCollisionFillParticles(particles, externalShapes.Size());
        ROCKS_ASSERT(filled.IsOk());
        (void)filled;
    }

    ClothCollisionTransforms(externalShapes, particles, frame, componentToSolver);
    if (changed) {
        ClothCollisionStartPose(particles);
    }

    cloth.externalRangeReset = false;
}

void ResetCollisionStartPose(ClothSolverCloth& cloth) noexcept {
    ClothCollisionStartPose(cloth.collisionParticles);
    ClothCollisionStartPose(cloth.externalParticles);
}

void ApplyCollisionPreSimulationTransforms(ClothSolverCloth& cloth,
                                           const Vec3& deltaLocation) noexcept {
    const Transform3f group(cloth.groupRotation, cloth.groupTranslation, ClothCollisionUnitScale);
    ClothCollisionPreSimulation(cloth.collisionParticles, group, deltaLocation);
    ClothCollisionPreSimulation(cloth.externalParticles, group, deltaLocation);
}

void ApplyClothCollisions(ClothSolverState& state, const ClothSolverCloth& cloth,
                          const ClothSolverLod& lod, float dt, float thickness,
                          float friction) noexcept {
    ClothCollisionApplyRange(state, cloth.collisionShapes, cloth.collisionConvexes,
                             cloth.collisionParticles, lod, dt, thickness, friction);
    // 11.7.5절: physics asset 형상 뒤 외부 형상이다.
    ROCKS_ASSERT(cloth.externalParticles.x.Size() == state.externalShapes.Size());
    ClothCollisionApplyRange(state, state.externalShapes, state.externalConvexes,
                             cloth.externalParticles, lod, dt, thickness, friction);
}

void UpdateCollisionKinematics(ClothSolverCloth& cloth, float alpha, float deltaTime) noexcept {
    ClothCollisionKinematics(cloth.collisionParticles, alpha, deltaTime);
    ClothCollisionKinematics(cloth.externalParticles, alpha, deltaTime);
}

} // namespace rocks::cloth_solver
