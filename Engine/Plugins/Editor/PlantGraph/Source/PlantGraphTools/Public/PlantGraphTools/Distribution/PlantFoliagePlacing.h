#pragma once

#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Distribution/PlantPalette.h>
#include <PlantGraphTools/Distribution/PlantSiteFinding.h>
#include <Task/WorkerScheduler.h>

// Foliage Distributor 노드의 계산이다(Docs/Design/Foliage 17.11–17.14절 — UE FPVFoliage).
namespace rocks::plant {

// 나무에 palette의 잎을 놓아 foliage에 더한다. 이미 있던 잎은 그대로 두고, 그 가까이는 비운다
// (maskDistance). 같은 입력이면 스레드의 수와 상관없이 같은 결과다.
//
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: FindPlantSites의 오류. 잎이 모두, 또는 비우기 전의 자리가
// PlantFoliage::MaxLeaves를 넘으면 CapacityExceeded.
// settings가 Validate를 통과하지 못하면 InvalidArgument. 할당 실패. 실패하면 foliage는 그대로다.
//
// 사용 예:
//   PlantFoliage foliage(allocator);
//   if (auto placed = PlacePlantFoliage(settings, palette, source, &scheduler, foliage); !placed) {
//       return placed;
//   }
//
// 스레드: 아무 스레드에서나 부른다. foliage의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
PlacePlantFoliage(const PlantFoliageDistributorSettings& settings, const PlantPalette& palette,
                  const PlantSiteSource& source, WorkerScheduler* scheduler, PlantFoliage& foliage,
                  const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
