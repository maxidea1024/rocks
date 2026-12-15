#include "ClothSolverInternal.h"

#include <Cloth/ClothMath.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>

namespace rocks::cloth_solver {

namespace {

// 요소마다 꼭짓점 수(e0, e1, p, q)와 공유 가장자리 꼭짓점 수다.
constexpr uint32 ClothBendingValence = 4;
constexpr uint32 ClothBendingEdgeValence = 2;
// UE UE_PI(float)다.
constexpr float ClothBendingPi = 3.1415926535897932f;
// UE GetScalingFactor의 SingleStepAngleLimit(π × 0.25)다.
constexpr float ClothBendingStepLimit = ClothBendingPi * 0.25f;
// UE SafeDivide의 SMALL_NUMBER다.
constexpr float ClothBendingSmallNumber = 1.0e-8f;

// UE FMath::Clamp(v, low, high)다(v < low ? low : (v < high ? v : high) — NaN은 high).
float ClothBendingClamp(float value, float low, float high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

float ClothBendingAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

// UE SafeDivide: 분모가 1e-8보다 크면 성분마다 나누고 아니면 0이다.
Vec3 ClothBendingSafeDivide(const Vec3& numerator, float denominator) noexcept {
    return denominator > ClothBendingSmallNumber ? numerator / denominator : Vec3(0.0f, 0.0f, 0.0f);
}

float ClothBendingSafeDivide(float numerator, float denominator) noexcept {
    return denominator > ClothBendingSmallNumber ? numerator / denominator : 0.0f;
}

const Vec3& ClothBendingCorner(const Array<Vec3>& positions, const Array<uint32>& particles,
                               usize element, uint32 corner) noexcept {
    return positions[particles[element * ClothBendingValence + corner]];
}

} // namespace

float BendingAngle(const Vec3& p1, const Vec3& p2, const Vec3& p3, const Vec3& p4) noexcept {
    const Vec3 normal1 = cloth_math::GetSafeNormal(Cross(p1 - p3, p2 - p3));
    const Vec3 normal2 = cloth_math::GetSafeNormal(Cross(p2 - p4, p1 - p4));
    const Vec3 sharedEdge = cloth_math::GetSafeNormal(p2 - p1);
    const float cosine = ClothBendingClamp(Dot(normal1, normal2), -1.0f, 1.0f);
    const float sine = ClothBendingClamp(Dot(Cross(normal2, normal1), sharedEdge), -1.0f, 1.0f);
    // UE FMath::Atan2(float) 다항식이다(Core 공용 — CXD21).
    return math::Atan2(sine, cosine);
}

void BendingGradients(const Vec3& p1, const Vec3& p2, const Vec3& p3, const Vec3& p4,
                      Vec3 (&gradients)[4]) noexcept {
    const Vec3 sharedEdge = cloth_math::GetSafeNormal(p2 - p1);
    const Vec3 cross1 = Cross(p1 - p3, p2 - p3);
    const float length1 = cross1.Length();
    const Vec3 normal1 = ClothBendingSafeDivide(cross1, length1);
    const Vec3 cross2 = Cross(p2 - p4, p1 - p4);
    const float length2 = cross2.Length();
    const Vec3 normal2 = ClothBendingSafeDivide(cross2, length2);
    const Vec3 normalCross = Cross(normal2, normal1);
    const float cosine = ClothBendingClamp(Dot(normal1, normal2), -1.0f, 1.0f);
    const float sine = ClothBendingClamp(Dot(normalCross, sharedEdge), -1.0f, 1.0f);
    const Vec3 d1 =
        ClothBendingSafeDivide(cosine * Cross(sharedEdge, normal2) - sine * normal2, length1);
    const Vec3 d2 =
        ClothBendingSafeDivide(cosine * Cross(normal1, sharedEdge) - sine * normal1, length2);
    const Vec3 g13 = Cross(p2 - p3, d1);
    const Vec3 g23 = Cross(d1, p1 - p3);
    const Vec3 g24 = Cross(p1 - p4, d2);
    const Vec3 g14 = Cross(d2, p2 - p4);
    gradients[0] = g13 + g14;
    gradients[1] = g23 + g24;
    gradients[2] = -g13 - g23;
    gradients[3] = -g14 - g24;
}

Result<void> BuildBendingElements(const ClothSolverState& state, ClothSolverLod& lod,
                                  const ClothConfig& config, const ClothSimMesh& mesh,
                                  Allocator& allocator) noexcept {
    ClothBendingElements& elements = lod.bendingElements;
    elements.enabled = true;
    Array<uint32> adjacent(allocator);
    if (auto collected = CollectAdjacentElements(lod, allocator, adjacent); !collected) {
        return collected;
    }

    // UE TrimKinematicConstraints: 네 입자가 모두 고정인 요소만 버리고 순서는 그대로다.
    if (auto reserved = elements.particles.TryReserve(adjacent.Size()); !reserved) {
        return reserved;
    }

    for (usize e = 0; e * ClothBendingValence < adjacent.Size(); ++e) {
        bool anyDynamic = false;
        for (uint32 k = 0; k < ClothBendingValence; ++k) {
            anyDynamic = anyDynamic || state.invM[adjacent[e * ClothBendingValence + k]] != 0.0f;
        }

        if (!anyDynamic) {
            continue;
        }

        for (uint32 k = 0; k < ClothBendingValence; ++k) {
            if (auto pushed = elements.particles.TryPushBack(adjacent[e * ClothBendingValence + k]);
                !pushed) {
                return pushed;
            }
        }
    }

    // UE CalculateFlatnessRestAngles: 시작 pose x로 정리 직후 순서에서 만든다.
    const usize count = elements.particles.Size() / ClothBendingValence;
    if (auto resized = elements.restAngles.TryResize(count); !resized) {
        return resized;
    }

    const Array<float>* flatnessMap =
        FindWeightMap(mesh, ClothWeightTarget::FlatnessRatio, lod.count);
    const float low = config.flatnessRatio.low;
    const float high = config.flatnessRatio.high;
    if (flatnessMap == nullptr && low == 1.0f) {
        for (float& rest : elements.restAngles) {
            rest = 0.0f;
        }
    } else {
        for (usize e = 0; e < count; ++e) {
            float value = low;
            if (flatnessMap != nullptr) {
                const float m0 =
                    (*flatnessMap)[elements.particles[e * ClothBendingValence] - lod.offset];
                const float m1 =
                    (*flatnessMap)[elements.particles[e * ClothBendingValence + 1] - lod.offset];
                value = low + ((high - low) * (m0 + m1)) * 0.5f;
            }

            const float flatness = ClothBendingClamp(value, 0.0f, 1.0f);
            const float angle = BendingAngle(ClothBendingCorner(state.x, elements.particles, e, 0),
                                             ClothBendingCorner(state.x, elements.particles, e, 1),
                                             ClothBendingCorner(state.x, elements.particles, e, 2),
                                             ClothBendingCorner(state.x, elements.particles, e, 3));
            elements.restAngles[e] =
                ClothBendingClamp((1.0f - flatness) * angle, -ClothBendingPi, ClothBendingPi);
        }
    }

    // UE 개발 빌드처럼 요소 수와 무관하게 색칠한다(CXD19 — 문턱 100은 shipping·test만).
    if (auto colored = ColorConstraints(state, lod, ClothBendingValence, allocator,
                                        elements.particles, &elements.restAngles, nullptr);
        !colored) {
        return colored;
    }

    if (auto resized = elements.buckled.TryResize(count); !resized) {
        return resized;
    }

    // 강성 번호는 최종 목록의 공유 가장자리 (e0, e1)로 만든다.
    Array<uint32> sharedEdges(allocator);
    if (auto reserved = sharedEdges.TryReserve(count * ClothBendingEdgeValence); !reserved) {
        return reserved;
    }

    for (usize e = 0; e < count; ++e) {
        for (uint32 k = 0; k < ClothBendingEdgeValence; ++k) {
            if (auto pushed =
                    sharedEdges.TryPushBack(elements.particles[e * ClothBendingValence + k]);
                !pushed) {
                return pushed;
            }
        }
    }

    if (auto indexed = BuildStiffnessIndices(
            lod, FindWeightMap(mesh, ClothWeightTarget::BendingStiffness, lod.count), sharedEdges,
            ClothBendingEdgeValence, elements.stiffness, elements.stiffnessIndices);
        !indexed) {
        return indexed;
    }

    return BuildStiffnessIndices(
        lod, FindWeightMap(mesh, ClothWeightTarget::BucklingStiffness, lod.count), sharedEdges,
        ClothBendingEdgeValence, elements.bucklingStiffness, elements.bucklingIndices);
}

void InitBendingElements(const ClothSolverState& state, ClothBendingElements& elements) noexcept {
    const float ratio = elements.bucklingRatio;
    const usize count = elements.restAngles.Size();
    for (usize e = 0; e < count; ++e) {
        const float angle = BendingAngle(ClothBendingCorner(state.x, elements.particles, e, 0),
                                         ClothBendingCorner(state.x, elements.particles, e, 1),
                                         ClothBendingCorner(state.x, elements.particles, e, 2),
                                         ClothBendingCorner(state.x, elements.particles, e, 3));
        const bool buckled = ClothBendingPi - ClothBendingAbs(angle) <
                             ratio * (ClothBendingPi - ClothBendingAbs(elements.restAngles[e]));
        elements.buckled[e] = buckled ? 1 : 0;
    }
}

void ApplyBendingElements(ClothSolverState& state, const ClothBendingElements& elements) noexcept {
    const bool stiffnessUsesMap = UsesWeightMap(elements.stiffness);
    const bool bucklingUsesMap = UsesWeightMap(elements.bucklingStiffness);
    const usize count = elements.restAngles.Size();
    for (usize e = 0; e < count; ++e) {
        const uint32* corners = elements.particles.Data() + e * ClothBendingValence;
        const Vec3 p1 = state.p[corners[0]];
        const Vec3 p2 = state.p[corners[1]];
        const Vec3 p3 = state.p[corners[2]];
        const Vec3 p4 = state.p[corners[3]];
        Vec3 gradients[ClothBendingValence];
        BendingGradients(p1, p2, p3, p4, gradients);
        const float angle = BendingAngle(p1, p2, p3, p4);
        const float denominator = ((state.invM[corners[0]] * gradients[0].LengthSquared() +
                                    state.invM[corners[1]] * gradients[1].LengthSquared()) +
                                   state.invM[corners[2]] * gradients[2].LengthSquared()) +
                                  state.invM[corners[3]] * gradients[3].LengthSquared();
        float k = 0.0f;
        if (elements.buckled[e] != 0) {
            k = bucklingUsesMap ? elements.bucklingStiffness.table[elements.bucklingIndices[e]]
                                : elements.bucklingStiffness.table[0];
        } else {
            k = stiffnessUsesMap ? elements.stiffness.table[elements.stiffnessIndices[e]]
                                 : elements.stiffness.table[0];
        }

        const float delta = ClothBendingClamp(k * (angle - elements.restAngles[e]),
                                              -ClothBendingStepLimit, ClothBendingStepLimit);
        const float scale = ClothBendingSafeDivide(delta, denominator);
        for (uint32 corner = 0; corner < ClothBendingValence; ++corner) {
            state.p[corners[corner]] -= (scale * state.invM[corners[corner]]) * gradients[corner];
        }
    }
}

} // namespace rocks::cloth_solver
