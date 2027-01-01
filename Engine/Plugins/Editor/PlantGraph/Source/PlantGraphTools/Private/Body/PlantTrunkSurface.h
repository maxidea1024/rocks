#pragma once

#include <Core/Math/Interval.h>
#include <Core/Math/Vector2.h>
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
//   PlantRingReach reach(surface, branch, generation, lengths);
//   reach.OpenRing(radius, lengthFromRoot, divisions, uRange.Size());
//   const float length = reach.At(turn, uv);
class PlantRingReach {
public:
    // lengths는 첫 고리와 마지막 고리의 뿌리에서 잰 길이다.
    PlantRingReach(const PlantTrunkSurface& surface, const PlantBranch& branch, uint32 generation,
                   const Interval<float>& lengths) noexcept;

    // uSpan은 고리 한 바퀴의 U의 폭이다.
    void OpenRing(float radius, float lengthFromRoot, uint32 divisions, float uSpan) noexcept;

    // 위쪽 벡터에서 turn바퀴 돈 정점의 길이다. uv는 그 정점의 UV 0이다.
    float At(double turn, const Vec2& uv) const noexcept;

private:
    const PlantTrunkSurface& surface_;
    const PlantProfileShape* shape_;
    const PlantHeightMap* heights_;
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
