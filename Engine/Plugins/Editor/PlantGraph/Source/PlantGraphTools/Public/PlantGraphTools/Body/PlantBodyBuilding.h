#pragma once

#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Surface/PlantBarkSheet.h>
#include <PlantGraphTools/Surface/PlantHeightMap.h>
#include <PlantGraphTools/Surface/PlantProfileShape.h>
#include <Task/WorkerScheduler.h>

// Mesh Builder 노드의 계산이다(Docs/Design/Foliage 17장 — UE FPVMeshBuilder).
namespace rocks::plant {

// 설정이 가리키는 에셋의 내용이다. 없어도 된다. 부르는 동안 산다.
struct PlantBodySurface {
    // 없으면 단면 설정은 듣지 않는다.
    const PlantProfileShape* shape = nullptr;
    // displacement.texture의 그림이다. 없으면 밀지 않는다. source가 BarkSheet면 읽지 않는다.
    const PlantHeightMap* heights = nullptr;
    // 없거나 모자라면 시트를 쓰는 머티리얼 항목은 자기 머티리얼을 통째로 쓴다.
    const PlantBarkSheet* sheet = nullptr;
};

// skeleton에서 메시가 된 나무를 만들어 body에 넣는다. 같은 입력이면 스레드의 수와 상관없이 비트까지
// 같은 결과다. 빈 뼈대면 빈 몸이다.
//
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: settings가 Validate를 통과하지 못하거나 뼈대가 규칙을 어기면 InvalidArgument. 다빈치
// 규칙이나 나이로 고르는 머티리얼을 쓰는데 성장 자료가 없으면 NotReady. 점이나 정점이 너무 많으면
// CapacityExceeded. cancel이 취소되면 Cancelled. 할당 실패. 실패하면 body는 그대로다.
//
// 사용 예:
//   PlantMeshBuilderSettings settings(allocator);
//   PlantBody body(allocator);
//   if (auto built = BuildPlantBody(settings, skeleton, &scheduler, body); !built) {
//       return built;
//   }
//
// 스레드: 아무 스레드에서나 부른다. body의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
BuildPlantBody(const PlantMeshBuilderSettings& settings, const PlantSkeleton& skeleton,
               WorkerScheduler* scheduler, PlantBody& body, const CancelToken& cancel = {},
               const PlantBodySurface& surface = {}) noexcept;

} // namespace rocks::plant
