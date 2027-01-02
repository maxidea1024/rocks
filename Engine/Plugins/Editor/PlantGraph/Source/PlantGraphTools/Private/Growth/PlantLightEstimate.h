#pragma once

#include "../Body/PlantBodyWork.h"

namespace rocks::plant {

// 모든 눈의 빛을 나무의 모양에서 어림한다(Docs/Design/Foliage 17.18절 — UE
// EstimateBudLightDetected). 바깥쪽이고 높을수록 밝다. 빛의 방향은 그대로다. 성장 자료가 없으면
// 아무 일도 하지 않는다. 오류: 규칙을 어긴 뼈대면 InvalidArgument, 취소, 할당 실패.
ROCKS_PLANTGRAPHTOOLS_API Result<void> EstimatePlantLight(const PlantBodyWork& work,
                                                          PlantSkeleton& skeleton) noexcept;

} // namespace rocks::plant
