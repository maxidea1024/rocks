#pragma once

#include "PlantBodyWork.h"

#include <Core/Containers/Array.h>

namespace rocks::plant {

// 점마다, 가지의 끝들과 뿌리를 싼 볼록 껍질까지의 거리(cm)를 낸다(Docs/Design/Foliage 17.6절 — UE
// ComputePointHullGradient). 납작해서 껍질이 없으면 모두 0이다. 오류: 취소, 할당 실패.
Result<void> MeasurePlantHullDistance(const PlantSkeleton& skeleton, const PlantBodyWork& work,
                                      Array<float>& distances) noexcept;

} // namespace rocks::plant
