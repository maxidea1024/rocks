#pragma once

#include "PlantGraft.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

namespace rocks::plant {

// 붙는 점을 정하고, 마디 가운데면 새 점을 host에 넣는다(Docs/Design/Foliage 17.18절 — UE
// AddInterpolatedPointToCollection). 가지의 자리와 굵기로 본 모양은 그대로다.
//
// baseRadii: 가지마다 시작하는 굵기(cm)다.
// grafts: 가지의 차례이고, point와 isAtEnd를 채운다.
//
// 오류: 점의 수가 한도를 넘으면 CapacityExceeded, 할당 실패. 실패하면 host는 버려야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> AttachPlantGrafts(Span<const float> baseRadii,
                                                         Span<PlantGraft> grafts,
                                                         PlantSkeleton& host) noexcept;

} // namespace rocks::plant
