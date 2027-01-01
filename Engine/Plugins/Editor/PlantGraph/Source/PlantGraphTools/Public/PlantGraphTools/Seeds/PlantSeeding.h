#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/Nodes/PlantSeedSettings.h>
#include <PlantGraphTools/Seeds/PlantSeeds.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

// 식물 그래프의 씨앗 노드의 계산이다(Docs/Design/Foliage 15.4절). 설정은 그 형식의 Validate를
// 통과한 값이어야 한다.
//
// 사용 예(열 포기의 밑동):
//   PlantPointScatterSettings scatter;
//   scatter.count = 10;
//   PlantSeeds seeds(allocator);
//   uint32 missing = 0;
//   if (auto placed = ScatterPlantSeeds(scatter, seeds, missing); !placed) { ... }
//   PlantSkeleton skeleton(allocator);
//   if (auto made = PlantSeedStems(PlantSeedSettings(), seeds, skeleton); !made) { ... }
//
// 오류: 할당 실패, cancel이 취소되면 Cancelled(출력은 쓰다 만 것이라 버린다). 스레드: 아무
// 스레드에서나 부른다.
namespace rocks::plant {

// 씨앗을 흩어 seeds에 넣는다(먼저 비운다). 같은 설정은 같은 자리를 낸다. missing은 간격을 지키며
// 놓을 자리를 찾지 못한 씨앗의 수다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> ScatterPlantSeeds(const PlantPointScatterSettings& settings,
                                                         PlantSeeds& seeds,
                                                         uint32& missing) noexcept;

// 씨앗마다 점 하나짜리 줄기를 만들어 skeleton에 넣는다(먼저 비운다). 식물, 가지, 눈의 번호는 씨앗의
// 차례대로 1부터다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> PlantSeedStems(const PlantSeedSettings& settings,
                                                      const PlantSeeds& seeds,
                                                      PlantSkeleton& skeleton,
                                                      const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
