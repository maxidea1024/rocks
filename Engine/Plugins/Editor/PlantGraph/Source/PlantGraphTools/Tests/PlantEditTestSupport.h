// 뼈대 고치기 시험이 함께 쓰는 재기다(Docs/Design/Foliage 15.6절).
#pragma once

#include "PlantSkeletonTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Edits/PlantSkeletonEdits.h>

namespace rocks::test::plant_skeleton {

inline bool IsNear(float a, float b, float tolerance = 0.001f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

inline bool IsNear(const Vec3& a, const Vec3& b, float tolerance = 0.001f) noexcept {
    return Distance(a, b) <= tolerance;
}

// 규칙을 지키는 뼈대인지다.
inline bool IsValid(const plant::PlantSkeleton& skeleton) noexcept {
    plant::PlantSkeletonTree tree(TestAllocator());
    plant::PlantSkeletonFault fault = plant::PlantSkeletonFault::None;
    return static_cast<bool>(tree.Build(skeleton, fault));
}

// 관계를 만들어 edit를 부르고, 결과가 규칙을 지키는지 본다.
template <class Settings>
Result<void> Edit(Result<void> (*edit)(const Settings&, const plant::PlantSkeletonTree&,
                                       plant::PlantSkeleton&) noexcept,
                  const Settings& settings, plant::PlantSkeleton& skeleton) noexcept {
    plant::PlantSkeletonTree tree(TestAllocator());
    plant::PlantSkeletonFault fault = plant::PlantSkeletonFault::None;
    if (auto built = tree.Build(skeleton, fault); !built) {
        return built;
    }

    CHECK(Settings::Validate(settings));
    auto edited = edit(settings, tree, skeleton);
    CHECK(IsValid(skeleton));
    return edited;
}

// 두 뼈대의 점과 가지가 비트까지 같은지다.
inline bool IsSameSkeleton(const plant::PlantSkeleton& a, const plant::PlantSkeleton& b) noexcept {
    if (a.points.Size() != b.points.Size() || a.branches.Size() != b.branches.Size() ||
        a.branchPoints.Size() != b.branchPoints.Size()) {
        return false;
    }

    for (usize index = 0; index < a.points.Size(); ++index) {
        const plant::PlantPoint& left = a.points[index];
        const plant::PlantPoint& right = b.points[index];
        if (left.position != right.position || left.radius != right.radius ||
            left.lengthFromRoot != right.lengthFromRoot ||
            left.lengthFromSeed != right.lengthFromSeed || left.budNumber != right.budNumber) {
            return false;
        }
    }

    for (usize index = 0; index < a.branchPoints.Size(); ++index) {
        if (a.branchPoints[index] != b.branchPoints[index]) {
            return false;
        }
    }

    return true;
}

// 가지의 마디 길이가 모두 같은지다. 두 뼈대의 가지와 점은 같다.
inline bool KeepsSegmentLengths(const plant::PlantSkeleton& before,
                                const plant::PlantSkeleton& after) noexcept {
    for (const plant::PlantBranch& branch : before.branches) {
        const Span<const uint32> points = before.PointsOf(branch);
        for (usize at = 1; at < points.Size(); ++at) {
            const float was = Distance(before.points[points[at]].position,
                                       before.points[points[at - 1]].position);
            const float is =
                Distance(after.points[points[at]].position, after.points[points[at - 1]].position);
            if (!IsNear(was, is, 0.01f)) {
                return false;
            }
        }
    }

    return true;
}

// 작은 식물에 성장 자료를 더한다. 끝눈은 자기 마디의 방향이고 세대는 가지의 것이다.
inline void BuildGrownPlant(plant::PlantSkeleton& skeleton) noexcept {
    BuildSmallPlant(skeleton);
    (void)skeleton.growth.TryResize(skeleton.points.Size());
    for (const plant::PlantBranch& branch : skeleton.branches) {
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            const usize from = at == 0 ? 0 : at - 1;
            plant::PlantBudGrowth& bud = skeleton.growth[points[at]];
            bud.directions.apical = (skeleton.points[points[from + 1]].position -
                                     skeleton.points[points[from]].position)
                                        .NormalizedOr(Vec3::Up());
            bud.development.generation = static_cast<int32>(branch.generation);
        }
    }
}

} // namespace rocks::test::plant_skeleton
