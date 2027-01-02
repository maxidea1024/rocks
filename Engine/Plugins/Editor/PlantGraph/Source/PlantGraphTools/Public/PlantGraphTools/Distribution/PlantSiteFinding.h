#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraph/Distribution/PlantDistributionSettings.h>
#include <PlantGraphTools/Distribution/PlantSite.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>
#include <Task/WorkerScheduler.h>

// 가지에서 놓을 자리를 찾는다(Docs/Design/Foliage 17.13절 — UE FPVFoliage, FPVGraft가 함께 쓰는
// 분포).
namespace rocks::plant {

// 자리를 찾을 나무다. 가리키는 것은 부르는 동안 살아 있어야 한다.
struct PlantSiteSource {
    const PlantSkeleton& skeleton;
    // skeleton의 관계다.
    const PlantSkeletonTree& tree;
    // 가지마다 시작하는 굵기(cm)다.
    Span<const float> baseRadii;
};

// 찾은 자리를 가지의 차례대로 sites에 쓴다. 같은 입력이면 스레드의 수와 상관없이 같은 결과다.
// 가지의 자리는 다른 가지의 수와 번호에 기대지 않는다.
//
// trunkOffset: 자리를 가지의 굵기의 이 배만큼 바깥으로 옮긴다.
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: 성장 자료를 쓰는 설정인데 그것이 없으면 NotReady. 자리가 maxSites를 넘으면
// CapacityExceeded. 길이나 자리가 유한하지 않으면 InvalidArgument. cancel이 취소되면 Cancelled.
// 할당 실패. 실패하면 sites는 비어 있다.
//
// 사용 예:
//   Array<PlantSite> sites(allocator);
//   const PlantSiteSource source{body.skeleton, tree, body.baseRadii.View()};
//   if (auto found = FindPlantSites(settings, source, 0.0f, 100000, nullptr, sites); !found) {
//       return found;
//   }
//
// 스레드: 아무 스레드에서나 부른다. sites의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
FindPlantSites(const PlantDistributionSettings& settings, const PlantSiteSource& source,
               float trunkOffset, usize maxSites, WorkerScheduler* scheduler,
               Array<PlantSite>& sites, const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
