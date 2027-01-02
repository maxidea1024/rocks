// 뼈대 시험이 함께 쓰는 작은 식물이다(Docs/Design/Foliage 15.6절).
#pragma once

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>
#include <TestSupport/Test.h>

namespace rocks::test::plant_skeleton {

inline Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 점을 x와 높이로 더한다. 눈 번호는 색인 + 1이고 길이는 부르는 쪽이 정한다. 돌려주는 값은 색인이다.
inline uint32 AddPoint(plant::PlantSkeleton& skeleton, Vec3 position, float radius = 1.0f,
                       float length = 0.0f) noexcept {
    plant::PlantPoint point;
    point.position = position;
    point.radius = radius;
    point.lengthFromRoot = length;
    point.lengthFromSeed = length;
    point.budNumber = static_cast<uint32>(skeleton.points.Size()) + 1;
    (void)skeleton.points.TryPushBack(point);
    skeleton.nextBudNumber = math::Max(skeleton.nextBudNumber, point.budNumber + 1);
    return point.budNumber - 1;
}

inline void AddBranch(plant::PlantSkeleton& skeleton, uint32 number, uint32 parent, uint32 plant,
                      uint32 generation, Span<const uint32> points) noexcept {
    plant::PlantBranch branch;
    branch.number = number;
    branch.parentNumber = parent;
    branch.plantNumber = plant;
    branch.generation = generation;
    branch.firstPoint = static_cast<uint32>(skeleton.branchPoints.Size());
    branch.pointCount = static_cast<uint32>(points.Size());
    (void)skeleton.branches.TryPushBack(branch);
    skeleton.nextBranchNumber = math::Max(skeleton.nextBranchNumber, number + 1);
    (void)skeleton.branchPoints.TryAppend(points);
}

// 점 0–3인 줄기(번호 1), 점 1에 붙은 가지(번호 2: 점 1, 4, 5), 점 2에 붙은 가지(번호 3: 점 2, 6),
// 번호 2의 끝 쪽에 붙은 가지(번호 4: 점 4, 7)다.
inline void BuildSmallPlant(plant::PlantSkeleton& skeleton) noexcept {
    for (uint32 index = 0; index < 4; ++index) {
        const float height = 100.0f * static_cast<float>(index);
        AddPoint(skeleton, Vec3(0.0f, 0.0f, height), 4.0f - static_cast<float>(index), height);
    }

    AddPoint(skeleton, Vec3(50.0f, 0.0f, 100.0f), 2.0f, 150.0f);
    AddPoint(skeleton, Vec3(100.0f, 0.0f, 100.0f), 1.0f, 200.0f);
    AddPoint(skeleton, Vec3(0.0f, 50.0f, 200.0f), 1.0f, 250.0f);
    AddPoint(skeleton, Vec3(50.0f, 50.0f, 100.0f), 1.0f, 200.0f);
    const uint32 trunk[] = {0, 1, 2, 3};
    const uint32 low[] = {1, 4, 5};
    const uint32 high[] = {2, 6};
    const uint32 twig[] = {4, 7};
    AddBranch(skeleton, 1, 0, 1, 1, trunk);
    AddBranch(skeleton, 2, 1, 1, 2, low);
    AddBranch(skeleton, 3, 1, 1, 2, high);
    AddBranch(skeleton, 4, 2, 1, 3, twig);
}

} // namespace rocks::test::plant_skeleton
