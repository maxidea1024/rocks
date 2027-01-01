#pragma once

#include "PlantGrowthState.h"

#include <PlantGraphTools/Growth/PlantLightField.h>

// 자라는 동안 빛을 가리는 잎이다(Docs/Design/Foliage 16.5절의 차례 14 — UE GenerateLeaves). 화면에
// 그릴 잎은 Foliage Distributor가 따로 놓는다.
namespace rocks::plant {

// 지금의 식물에 난 잎을 leaves 뒤에 더한다. 크기는 지난해까지의 나이로 정하므로 한 해를 시작하기
// 전에 부른다. 오류: 할당 실패.
Result<void> PlacePlantLeaves(const PlantGrowthStep& step, const PlantMesh& mesh,
                              Array<PlantShadowMesh>& leaves) noexcept;

} // namespace rocks::plant
