#pragma once

#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

// 마디 가운데에 놓을 점이다(Docs/Design/Foliage 17.5절 — UE AddInterpolatedPointToCollection).
namespace rocks::plant {

// 두 점 사이의 점이다. fromRadius는 앞 점에서 이 가지의 굵기다(부모의 점이면 가지의 시작 굵기).
// 번호는 0이다.
PlantPoint MixPlantPoints(const PlantPoint& from, float fromRadius, const PlantPoint& to,
                          float along) noexcept;

// 두 점 사이의 성장 자료다. own은 가지의 것인 앞 점이고, 가지의 첫 마디면 둘째 점이다. 방향과
// 발달은 거기서, 나머지는 부모의 것일 수 있는 from에서 섞는다. 싹튼 눈이고 키는 0이다.
PlantBudGrowth MixPlantGrowth(const PlantBudGrowth& from, const PlantBudGrowth& own,
                              const PlantBudGrowth& to, float along) noexcept;

} // namespace rocks::plant
