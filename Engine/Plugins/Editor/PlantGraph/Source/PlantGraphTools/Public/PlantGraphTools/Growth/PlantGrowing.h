#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <PlantGraph/Growth/PlantGrowerSettings.h>
#include <PlantGraphTools/Growth/PlantMesh.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <Task/WorkerScheduler.h>

// Grower 노드의 계산이다(Docs/Design/Foliage 16장 — UE FPVGrower).
namespace rocks::plant {

// 자라는 동안 빛을 가리는 메시다. 가지가 피하거나 잘리지는 않는다.
struct PlantObstacle {
    // GrowPlants가 끝날 때까지 산다.
    const PlantMesh* mesh = nullptr;
    Transform3d placement;
};

struct PlantGrowthInputs {
    // 빛을 가리는 잎의 꼴이다. 앞이 +X, 위가 +Z이고 밑동이 원점이다. nullptr이면 안에 든 작은 잎을
    // 쓴다.
    const PlantMesh* leafMesh = nullptr;
    Span<const PlantObstacle> obstacles;
    // 빛을 나눠 잴 곳이다. nullptr이면 혼자 잰다. 결과는 같다.
    WorkerScheduler* scheduler = nullptr;
};

// skeleton의 식물을 settings.growthCycles년 키운다. 씨앗(PlantSeedStems의 결과)이면 처음부터, 앞
// 성장의 결과면 그 뒤를 잇는다. 같은 입력이면 비트까지 같은 결과다. 비었으면 그대로 빈 것이다.
//
// 오류: settings가 Validate를 통과하지 못하거나, 뼈대가 규칙을 어기거나, 성장 자료가 없거나,
// 장애물에 메시가 없거나, 값이 유한하지 않게 되면 InvalidArgument. 점이나 가지가
// PlantSkeletonTree의 상한을 넘거나 잎이 200만을 넘으면 CapacityExceeded. cancel이 취소되면
// Cancelled. 할당 실패. 실패하면 skeleton은 그대로다.
//
// 사용 예:
//   PlantGrowerSettings settings(allocator);
//   settings.growthCycles = 20;
//   PlantGrowthInputs inputs;
//   inputs.scheduler = &scheduler;
//   if (auto grown = GrowPlants(settings, inputs, skeleton, cancel); !grown) {
//       return grown;
//   }
//
// 스레드: 아무 스레드에서나 부른다. scheduler의 worker에서 부르면 빛을 나누지 않는다. skeleton의
// allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void> GrowPlants(const PlantGrowerSettings& settings,
                                                  const PlantGrowthInputs& inputs,
                                                  PlantSkeleton& skeleton,
                                                  const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
