#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 가지를 도중에서 자르는 계산이 함께 쓰는 것이다(Docs/Design/Foliage 15.4, 16.9절): Carve와 Object
// Interaction.
namespace rocks::plant {

// 자른 자리로 옮긴 점은 앞 점에서 적어도 마디의 이만큼 떨어진다(UE와 같다).
inline constexpr float LeastPlantCutFraction = 0.1f;

// 뺄 점과 가지의 표시다.
struct PlantRemovalMarks {
    explicit PlantRemovalMarks(Allocator& allocator) noexcept
        : points(allocator), branches(allocator) {
    }

    Result<void> Begin(const PlantSkeleton& skeleton) noexcept {
        auto sized = points.TryResize(skeleton.points.Size());
        return sized ? branches.TryResize(skeleton.branches.Size()) : Move(sized);
    }

    Array<bool> points;
    Array<bool> branches;
};

// 두 점 사이의 점이다. 번호와 성장 자료는 to의 것이다.
PlantPoint PlantPointBetween(const PlantPoint& from, const PlantPoint& to, float fraction) noexcept;

// 가지를 자를 자리다. 가지의 point번째 점을 그 앞 점에서 마디의 fraction만큼 간 자리로 옮기고, 그
// 뒤를 모두 뺀다. point는 1 이상이다.
struct PlantBranchCut {
    uint32 branch = 0;
    usize point = 0;
    float fraction = 0.0f;
};

// source의 가지를 자른다. 옮긴 점과 줄인 굵기는 skeleton에, 뺄 점과 가지는 marks에 적는다. 자른
// 점부터 붙어 있던 가지는 뺀다. skeleton은 source의 사본이다. 남은 점의 굵기에 곱한 비율을
// 돌려준다.
float CutPlantBranch(const PlantSkeleton& source, const PlantSkeletonTree& tree,
                     const PlantBranchCut& cut, PlantSkeleton& skeleton,
                     PlantRemovalMarks& marks) noexcept;

} // namespace rocks::plant
