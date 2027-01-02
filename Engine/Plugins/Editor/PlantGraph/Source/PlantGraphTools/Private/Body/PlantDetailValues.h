#pragma once

#include "PlantBodyWork.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <PlantGraph/Body/PlantMeshDetailSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

// 점마다 메시를 얼마나 촘촘히 둘지 정하는 값이다(Docs/Design/Foliage 17.6절 — UE
// ComputePointGradients와 네 가지 gradient). 나무 전체를 함께 잰다.
class PlantDetailValues {
public:
    explicit PlantDetailValues(Allocator& allocator) noexcept
        : hull_(allocator), trunk_(allocator), ground_(allocator) {
    }

    // settings는 이 값보다 오래 산다. 세기가 0인 것은 재지 않는다. 오류: 취소, 할당 실패.
    Result<void> Measure(const PlantMeshDetailSettings& settings, const PlantSkeleton& skeleton,
                         const PlantSkeletonTree& tree, const PlantBodyWork& work) noexcept;

    float ThickestRadius() const noexcept {
        return thickest_;
    }

    // 가장 굵은 점에 대한 굵기다. 0 이상 1 이하이고, 모두 0이면 0이다.
    float RadiusShare(float radius) const noexcept;

    // 바깥, 줄기, 땅이 점을 지키는 만큼의 합이다.
    float PlaceRetention(uint32 point) const noexcept;

    // 굵기가 점을 지키는 만큼이다.
    float RadiusRetention(float radius) const noexcept;

    // 고리의 정점 수를 정하는 비율이다. 0 이상 1 이하다.
    float DivisionShare(uint32 point, float radius) const noexcept;

private:
    Result<void> MeasureHull(const PlantSkeleton& skeleton, const PlantBodyWork& work) noexcept;
    Result<void> MeasureTrunk(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                              const PlantBodyWork& work) noexcept;
    Result<void> MeasureGround(const PlantSkeleton& skeleton) noexcept;

    const PlantMeshDetailSettings* settings_ = nullptr;
    float thickest_ = 0.0f;
    // 점마다 1에서 뺀 값이다. 재지 않았으면 비었다.
    Array<float> hull_;
    Array<float> trunk_;
    Array<float> ground_;
};

} // namespace rocks::plant
