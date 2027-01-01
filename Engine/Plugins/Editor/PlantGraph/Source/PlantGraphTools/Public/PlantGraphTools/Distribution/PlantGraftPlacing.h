#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantGraftDistributorSettings.h>
#include <PlantGraphTools/Distribution/PlantGraftSource.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>
#include <Task/WorkerScheduler.h>

// 나무의 가지에 작은 나무를 붙인다(Docs/Design/Foliage 17.17절 — UE FPVGraft).
namespace rocks::plant {

// 붙일 나무가 하나라도 있는지다. 점이 둘보다 적은 줄기는 붙일 수 없다.
ROCKS_PLANTGRAPHTOOLS_API bool HasPlantToGraft(Span<const PlantGraftSource> sources) noexcept;

// host에 sources의 식물을 붙여 result에 쓴다. 자리와 조건은 모두 붙이기 전의 나무에서 정한다. 같은
// 입력이면 스레드의 수와 상관없이 같은 결과다. 붙일 것이 없으면 host의 사본이다.
//
// tree: host의 관계다.
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: host와 붙일 나무 가운데 한쪽만 성장 자료가 있거나, 성장 자료를 쓰는 설정인데 그것이 없으면
// NotReady. 점이나 가지가 뼈대의 한도를 넘으면 CapacityExceeded. 설정이나 길이가 잘못되면
// InvalidArgument. cancel이 취소되면 Cancelled. 할당 실패. 실패하면 result는 버려야 한다.
//
// 사용 예:
//   const PlantGraftSource twig{.skeleton = &twigSkeleton, .tree = &twigTree};
//   PlantSkeleton result(allocator);
//   if (auto done = GraftPlants(settings, Span<const PlantGraftSource>(&twig, 1), host, tree,
//                               nullptr, result);
//       !done) {
//       return done;
//   }
//
// 스레드: 아무 스레드에서나 부른다. result의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
GraftPlants(const PlantGraftDistributorSettings& settings, Span<const PlantGraftSource> sources,
            const PlantSkeleton& host, const PlantSkeletonTree& tree, WorkerScheduler* scheduler,
            PlantSkeleton& result, const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
