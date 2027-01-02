#pragma once

#include "PlantTrunkMaterials.h"

#include <Core/Math/Interval.h>
#include <PlantGraph/Body/PlantDisplacementSettings.h>
#include <PlantGraph/Body/PlantProfileDetailSettings.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Surface/PlantHeightMap.h>
#include <PlantGraphTools/Surface/PlantProfileShape.h>

namespace rocks::plant {

// 줄기의 겉을 단면과 높이 그림으로 바꾸는 것이다. 둘 다 없어도 된다.
struct PlantTrunkSurface {
    const PlantProfileDetailSettings& profile;
    const PlantProfileShape* shape = nullptr;
    const PlantDisplacementSettings& displacement;
    const PlantHeightMap* heights = nullptr;
    // 가장 굵은 점의 굵기다.
    float thickestRadius = 0.0f;
};

// 가지 하나의 고리마다 정점이 축에서 떨어진 길이를 낸다(Docs/Design/Foliage 20.2, 20.3절 — UE
// GenerateBranchMeshData).
//
// 사용 예:
//   PlantRingReach reach(surface, material, branch, generation, lengths);
//   reach.OpenRing(radius, lengthFromRoot, divisions);
//   const float length = reach.At(turn, across, v);
class PlantRingReach {
public:
    // lengths는 첫 고리와 마지막 고리의 뿌리에서 잰 길이다.
    PlantRingReach(const PlantTrunkSurface& surface, const PlantBranchMaterial& material,
                   const PlantBranch& branch, uint32 generation,
                   const Interval<float>& lengths) noexcept;

    void OpenRing(float radius, float lengthFromRoot, uint32 divisions) noexcept;

    // 위쪽 벡터에서 turn바퀴 돈 정점의 길이다. across는 가지에 보이는 그림에서 왼쪽부터 잰
    // 자리(0–1)이고 v는 그 정점의 UV 0의 V다.
    float At(double turn, float across, float v) const noexcept;

private:
    const PlantTrunkSurface& surface_;
    const PlantProfileShape* shape_;
    const PlantHeightMap* heights_ = nullptr;
    // across가 0인 곳의 U, 한 바퀴의 U, V에 곱하는 수다. 높이 그림의 것이다.
    float uStart_ = 0.0f;
    float uSpan_ = 1.0f;
    float vScale_ = 1.0f;
    Interval<float> lengths_;
    float radius_ = 0.0f;
    // 단면과 둥근 모양을 섞는 몫이다.
    float profileShare_ = 0.0f;
    // 이웃한 정점 사이의 바퀴 수다.
    double spacing_ = 0.0;
    // 높이 1이 미는 길이다.
    float push_ = 0.0f;
    uint32 level_ = 0;
};

} // namespace rocks::plant
