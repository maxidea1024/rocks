#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Distribution/PlantGraftSource.h>

// 붙일 작은 나무를 옮겨 적기 쉬운 차례로 정리한 것이다(Docs/Design/Foliage 17.18절).
namespace rocks::plant {

class PlantGraftStock {
public:
    // RankOfPoint가 줄기의 첫 점에 내는 값이다. 그 점은 붙는 점으로 바뀐다.
    static constexpr uint32 AtRoot = NumericLimits<uint32>::Max();

    struct Plant {
        uint32 source = 0;
        // 가리개면 아래의 값은 쓰지 않는다.
        bool isMask = false;
        // 줄기의 가지와 첫 점이다.
        uint32 trunk = 0;
        uint32 root = 0;
        // points_, branches_의 구간이다.
        uint32 firstPoint = 0;
        uint32 pointCount = 0;
        uint32 firstBranch = 0;
        uint32 branchCount = 0;
        // 눈의 나이 가운데 가장 큰 것이다.
        int32 years = 0;
        // 줄기의 길이(cm)다.
        float length = 0.0f;
        // 첫 점에서 갈라지는 눈들의 daVinci의 합이다.
        float daVinci = 0.0f;
    };

    ROCKS_PLANTGRAPHTOOLS_API explicit PlantGraftStock(Allocator& allocator) noexcept;

    // 항목의 차례, 그 안에서는 줄기의 차례로 후보를 만든다. 가리개도 후보다. sources는 이것보다
    // 오래 산다. 오류: 할당 실패.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Build(Span<const PlantGraftSource> sources) noexcept;

    // 후보다.
    Span<const Plant> Plants() const noexcept {
        return plants_.View();
    }

    const PlantSkeleton& SkeletonOf(const Plant& plant) const noexcept {
        return *sources_[plant.source].skeleton;
    }

    const PlantConditionValues& ConditionsOf(const Plant& plant) const noexcept {
        return sources_[plant.source].conditions;
    }

    // 부모 가지의 색인이다. 줄기에는 부르지 않는다.
    uint32 ParentOf(const Plant& plant, uint32 branch) const noexcept {
        return sources_[plant.source].tree->Parent(branch);
    }

    // 줄기의 첫 점을 뺀 점들이다. 뼈대의 점 색인이다.
    Span<const uint32> PointsOf(const Plant& plant) const noexcept {
        return points_.View().Slice(plant.firstPoint, plant.pointCount);
    }

    // 줄기가 맨 앞인 가지들이다. 뼈대의 가지 색인이다.
    Span<const uint32> BranchesOf(const Plant& plant) const noexcept {
        return branches_.View().Slice(plant.firstBranch, plant.branchCount);
    }

    // PointsOf에서 그 점의 차례다.
    uint32 RankOfPoint(const Plant& plant, uint32 point) const noexcept {
        return pointRanks_[firstRanks_[plant.source].points + point];
    }

    // BranchesOf에서 그 가지의 차례다.
    uint32 RankOfBranch(const Plant& plant, uint32 branch) const noexcept {
        return branchRanks_[firstRanks_[plant.source].branches + branch];
    }

private:
    struct FirstRanks {
        uint32 points = 0;
        uint32 branches = 0;
    };

    Result<void> AddPlants(uint32 source) noexcept;
    Result<void> AddBranch(uint32 branch, Plant& plant) noexcept;

    Span<const PlantGraftSource> sources_;
    Array<Plant> plants_;
    Array<uint32> points_;
    Array<uint32> branches_;
    Array<FirstRanks> firstRanks_;
    Array<uint32> pointRanks_;
    Array<uint32> branchRanks_;
};

} // namespace rocks::plant
