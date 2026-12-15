#include "ClothSolverInternal.h"

#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::cloth_solver {

namespace {

// UE FPBDLongRangeConstraintsBase::MinTetherScale·MaxTetherScale다.
constexpr float ClothTetherMinScale = 0.01f;
constexpr float ClothTetherMaxScale = 10.0f;
// Chaos TVector::SafeNormalize 기본 epsilon(제곱 길이)이다.
constexpr float ClothTetherSafeNormalizeEpsilon = 1.0e-4f;
// UE FPBDWeightMap::HasWeightMap의 UE_KINDA_SMALL_NUMBER다.
constexpr float ClothAttachWeightMapRangeThreshold = 1.0e-4f;
// legacy 설정의 최대 거리·backstop low·high다(배율은 map 안에 있다 — 9.6.1절).
constexpr float ClothAttachLegacyBase = 0.0f;
constexpr float ClothAttachLegacyRange = 1.0f;
// UE UE_SMALL_NUMBER(구 dead zone 제곱 반지름)다.
constexpr float ClothAttachDeadZoneSquared = 1.0e-8f;

// UE FMath::Clamp(v, low, high)다(v < low ? low : (v < high ? v : high) — NaN은 high).
float ClothAttachClamp(float value, float low, float high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

float ClothAttachAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

bool ClothAttachEnabled(const ClothWeightedValue& value) noexcept {
    return value.low > 0.0f || value.high > 0.0f;
}

// 9.6.3절: map이 있으면 입자마다 (uint8)(clamp01(m) × 15) 번호와 16칸, 없으면 1칸이다.
Result<void> ClothAttachParticleIndices(const Array<float>* weightMap, uint32 count,
                                        uint32 tableCapacity, uint32& outTableSize,
                                        Array<uint8>& outIndices) noexcept {
    outTableSize = 1;
    outIndices.Clear();
    if (weightMap == nullptr || count == 0) {
        return Result<void>::Success();
    }

    if (auto resized = outIndices.TryResize(count); !resized) {
        return resized;
    }

    const float tableScale = static_cast<float>(tableCapacity - 1);
    for (uint32 i = 0; i < count; ++i) {
        outIndices[i] =
            static_cast<uint8>(ClothAttachClamp((*weightMap)[i], 0.0f, 1.0f) * tableScale);
    }

    outTableSize = tableCapacity;
    return Result<void>::Success();
}

float ClothAttachStiffnessAt(const ClothStiffness& stiffness, const Array<uint8>& indices,
                             uint32 particle, bool usesMap) noexcept {
    return usesMap ? stiffness.table[indices[particle]] : stiffness.table[0];
}

} // namespace

Result<void> BuildLodAttachments(ClothSolverLod& lod, const ClothConfig& config,
                                 const ClothSimMesh& mesh) noexcept {
    if (ClothAttachEnabled(config.tetherStiffness)) {
        ClothTetherConstraints& tethers = lod.tethers;
        tethers.enabled = true;
        tethers.tethers =
            config.useGeodesicDistance ? &mesh.geodesicTethers : &mesh.euclideanTethers;
        tethers.stiffness = ClothStiffness{};
        tethers.scale = ClothWeightTable{};
        if (auto indexed = ClothAttachParticleIndices(
                FindWeightMap(mesh, ClothWeightTarget::TetherStiffness, lod.count), lod.count,
                ClothStiffness::TableCapacity, tethers.stiffness.tableSize,
                tethers.stiffnessIndices);
            !indexed) {
            return indexed;
        }

        if (auto indexed = ClothAttachParticleIndices(
                FindWeightMap(mesh, ClothWeightTarget::TetherScale, lod.count), lod.count,
                ClothWeightTable::TableCapacity, tethers.scale.tableSize, tethers.scaleIndices);
            !indexed) {
            return indexed;
        }
    }

    // 9.6.1절: legacy 설정은 map이 없으면 최대 거리·backstop을 끈다.
    if (const Array<float>* radii = FindWeightMap(mesh, ClothWeightTarget::MaxDistance, lod.count);
        radii != nullptr) {
        lod.maxDistance.enabled = true;
        lod.maxDistance.radii = radii;
    }

    const Array<float>* backstopRadii =
        FindWeightMap(mesh, ClothWeightTarget::BackstopRadius, lod.count);
    const Array<float>* backstopDistances =
        FindWeightMap(mesh, ClothWeightTarget::BackstopDistance, lod.count);
    if (backstopRadii != nullptr && backstopDistances != nullptr) {
        lod.backstop.enabled = true;
        lod.backstop.radii = backstopRadii;
        lod.backstop.distances = backstopDistances;
        lod.backstop.legacy = config.useLegacyBackstop;
    }

    if (ClothAttachEnabled(config.animDriveStiffness)) {
        ClothAnimDriveConstraint& animDrive = lod.animDrive;
        animDrive.enabled = true;
        animDrive.stiffness = ClothStiffness{};
        animDrive.damping = ClothStiffness{};
        if (auto indexed = ClothAttachParticleIndices(
                FindWeightMap(mesh, ClothWeightTarget::AnimDriveStiffness, lod.count), lod.count,
                ClothStiffness::TableCapacity, animDrive.stiffness.tableSize,
                animDrive.stiffnessIndices);
            !indexed) {
            return indexed;
        }

        return ClothAttachParticleIndices(
            FindWeightMap(mesh, ClothWeightTarget::AnimDriveDamping, lod.count), lod.count,
            ClothStiffness::TableCapacity, animDrive.damping.tableSize, animDrive.dampingIndices);
    }

    return Result<void>::Success();
}

void PrepareTetherScale(ClothWeightTable& scale, const ClothWeightedValue& value,
                        float meshScale) noexcept {
    const float low =
        ClothAttachClamp(value.low, ClothTetherMinScale, ClothTetherMaxScale) * meshScale;
    const float high =
        ClothAttachClamp(value.high, ClothTetherMinScale, ClothTetherMaxScale) * meshScale;
    if (scale.prepared && scale.low == low && scale.high == high) {
        return;
    }

    scale.low = low;
    scale.high = high;
    scale.prepared = true;
    const float range = high - low;
    const float increment =
        scale.tableSize > 1 ? 1.0f / static_cast<float>(scale.tableSize - 1) : 1.0f;
    for (uint32 i = 0; i < scale.tableSize; ++i) {
        const float weight = static_cast<float>(i) * increment;
        scale.table[i] = low + weight * range;
    }
}

bool UsesWeightTable(const ClothWeightTable& table) noexcept {
    return table.tableSize > 1 &&
           ClothAttachAbs(table.low - table.high) > ClothAttachWeightMapRangeThreshold;
}

void ApplyTethers(ClothSolverState& state, const ClothSolverLod& lod) noexcept {
    const ClothTetherConstraints& constraints = lod.tethers;
    const bool stiffnessUsesMap = UsesWeightMap(constraints.stiffness);
    const bool scaleUsesMap = UsesWeightTable(constraints.scale);
    // 묶음은 tethers 배열의 연속 구간이라 배열 순서가 묶음 순서다. 묶음 안은 같은 동적 입자를 두
    // 번 쓰지 않아 차례로 적용해도 UE 병렬 적용과 같다.
    for (const ClothTether& tether : constraints.tethers->tethers) {
        const uint32 endLocal = static_cast<uint32>(tether.dynamicIndex);
        const uint32 start = lod.offset + static_cast<uint32>(tether.kinematicIndex);
        const uint32 end = lod.offset + endLocal;
        const float k = ClothAttachStiffnessAt(constraints.stiffness, constraints.stiffnessIndices,
                                               endLocal, stiffnessUsesMap);
        const float scale = scaleUsesMap
                                ? constraints.scale.table[constraints.scaleIndices[endLocal]]
                                : constraints.scale.table[0];
        const float targetLength = tether.referenceLength * scale;
        Vec3 direction = state.p[start] - state.p[end];
        const float squareSum = direction.LengthSquared();
        float length = 0.0f;
        if (squareSum < ClothTetherSafeNormalizeEpsilon) {
            direction = Vec3(1.0f, 0.0f, 0.0f);
        } else {
            length = math::Sqrt(squareSum);
            direction = direction / length;
        }

        const float offset = length - targetLength;
        const Vec3 delta = offset < 0.0f ? Vec3(0.0f, 0.0f, 0.0f) : offset * direction;
        state.p[end] += k * delta;
    }
}

void ApplyMaxDistance(ClothSolverState& state, const ClothSolverLod& lod, float scale) noexcept {
    const Array<float>& radii = *lod.maxDistance.radii;
    for (uint32 i = 0; i < lod.count; ++i) {
        const uint32 particle = lod.offset + i;
        if (state.invM[particle] == 0.0f) {
            continue;
        }

        const float radius = (ClothAttachLegacyBase + ClothAttachLegacyRange * radii[i]) * scale;
        const Vec3& center = state.interpolatedAnimPositions[particle];
        const Vec3 centerToParticle = state.p[particle] - center;
        const float distanceSquared = centerToParticle.LengthSquared();
        if (distanceSquared > radius * radius + ClothAttachDeadZoneSquared) {
            const float distance = math::Sqrt(distanceSquared);
            state.p[particle] = center + (radius / distance) * centerToParticle;
        }
    }
}

void ApplyBackstop(ClothSolverState& state, const ClothSolverLod& lod, float meshScale) noexcept {
    const ClothBackstopConstraint& backstop = lod.backstop;
    const Array<float>& radii = *backstop.radii;
    const Array<float>& distances = *backstop.distances;
    for (uint32 i = 0; i < lod.count; ++i) {
        const uint32 particle = lod.offset + i;
        if (state.invM[particle] == 0.0f) {
            continue;
        }

        const Vec3& animationPosition = state.interpolatedAnimPositions[particle];
        const Vec3& animationNormal = state.interpolatedAnimNormals[particle];
        const float offsetDistance =
            (ClothAttachLegacyBase + ClothAttachLegacyRange * distances[i]) * meshScale;
        const float radius =
            (ClothAttachLegacyBase + ClothAttachLegacyRange * radii[i]) * meshScale;
        // legacy는 거리에 반지름이 이미 들어 있다.
        const Vec3 center = backstop.legacy
                                ? animationPosition - offsetDistance * animationNormal
                                : animationPosition - (radius + offsetDistance) * animationNormal;
        const Vec3 centerToParticle = state.p[particle] - center;
        const float distanceSquared = centerToParticle.LengthSquared();
        if (distanceSquared < ClothAttachDeadZoneSquared) {
            state.p[particle] =
                backstop.legacy ? animationPosition - (offsetDistance - radius) * animationNormal
                                : animationPosition - offsetDistance * animationNormal;
        } else if (distanceSquared < radius * radius) {
            state.p[particle] = center + (radius / math::Sqrt(distanceSquared)) * centerToParticle;
        }
    }
}

void ApplyAnimDrive(ClothSolverState& state, const ClothSolverLod& lod, float dt) noexcept {
    const ClothAnimDriveConstraint& animDrive = lod.animDrive;
    const bool stiffnessUsesMap = UsesWeightMap(animDrive.stiffness);
    const bool dampingUsesMap = UsesWeightMap(animDrive.damping);
    for (uint32 i = 0; i < lod.count; ++i) {
        const uint32 particle = lod.offset + i;
        if (state.invM[particle] == 0.0f) {
            continue;
        }

        const float stiffness = ClothAttachStiffnessAt(
            animDrive.stiffness, animDrive.stiffnessIndices, i, stiffnessUsesMap);
        const float damping =
            ClothAttachStiffnessAt(animDrive.damping, animDrive.dampingIndices, i, dampingUsesMap);
        Vec3& position = state.p[particle];
        position -= stiffness * (position - state.interpolatedAnimPositions[particle]);
        const Vec3 particleDisplacement = position - state.x[particle];
        const Vec3 animationDisplacement = state.animVelocities[particle] * dt;
        const Vec3 relativeDisplacement = particleDisplacement - animationDisplacement;
        position -= damping * relativeDisplacement;
    }
}

} // namespace rocks::cloth_solver
