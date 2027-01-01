#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

namespace rocks::plant {

// 가지의 마디를 고르게 나눠 skeleton에 점을 더하고, 점마다 나온 곳을 origins에 쓴다(Docs/Design/
// Foliage 17.5절 — UE AddPointsToSkeleton). 원래 점은 색인과 번호가 그대로이고, 더한 점은 가지의
// 차례로 그 뒤에 붙는다. baseRadii는 가지마다 시작하는 굵기다. 가지의 점이 늘므로
// PlantSkeletonTree를 다시 만들어야 한다.
//
// 오류: 점이 PlantSkeletonTree::MaxPoints를 넘으면 CapacityExceeded, 할당 실패. 실패하면 skeleton은
// 버려야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> SubdividePlant(int32 resolution, Span<const float> baseRadii,
                                                      PlantSkeleton& skeleton,
                                                      Array<PlantBodyOrigin>& origins) noexcept;

} // namespace rocks::plant
