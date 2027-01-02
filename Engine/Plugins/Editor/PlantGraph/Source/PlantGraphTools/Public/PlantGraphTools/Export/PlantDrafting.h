#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>
#include <PlantGraphTools/Export/PlantExportFault.h>
#include <PlantGraphTools/Export/PlantLeafMesh.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>
#include <Task/WorkerScheduler.h>

// 나무를 내보낼 메시로 만든다(Docs/Design/Foliage 19.3, 19.6절).
namespace rocks::plant {

struct PlantDraftInput {
    const PlantBody& body;
    // body.skeleton의 관계다.
    const PlantSkeletonTree& tree;
    // 잎이 없으면 null이다.
    const PlantFoliage* foliage = nullptr;
    // 정하지 않았으면 null이다. 그러면 가장 많이 놓는다.
    const PlantBones* bones = nullptr;
    // foliage->meshes와 차례와 수가 같다. 잎을 내보내지 않으면 비어도 된다.
    Span<const PlantLeafMesh> leafMeshes{};
};

// 내보낼 수 없었던 까닭이다.
struct PlantDraftProblem {
    PlantExportFault fault = PlantExportFault::None;
    // 넘친 것의 수와 한도다. TooManyBones의 수는 한도보다 하나 많은 것까지만 센다.
    // EmptyLeafMesh면 수가 아니라 잎 메시의 번호다.
    usize count = 0;
    usize limit = 0;
};

// 사용 예:
//   PlantExportDraft draft(allocator);
//   PlantDraftProblem problem;
//   auto made = BuildPlantExportDraft(
//       settings, {.body = value.Body(), .tree = value.BodyTree(), .foliage = value.Foliage(),
//                  .bones = value.Bones(), .leafMeshes = leaves.View()},
//       scheduler, draft, problem);
//
// scheduler: 일을 나눌 곳이다. nullptr이면 부른 스레드에서 모두 한다.
//
// 오류: 내보낼 수 없는 나무면 InvalidArgument나 CapacityExceeded와 problem, 취소하면 Cancelled,
// 할당 실패(뒤의 둘은 problem이 None). 실패하면 draft는 그대로다.
//
// 스레드: 아무 스레드에서나 부른다. draft의 allocator는 여러 스레드에서 써도 되는 것이어야 한다.
ROCKS_PLANTGRAPHTOOLS_API Result<void>
BuildPlantExportDraft(const PlantExportSettings& settings, const PlantDraftInput& input,
                      WorkerScheduler* scheduler, PlantExportDraft& draft,
                      PlantDraftProblem& problem, const CancelToken& cancel = {}) noexcept;

} // namespace rocks::plant
