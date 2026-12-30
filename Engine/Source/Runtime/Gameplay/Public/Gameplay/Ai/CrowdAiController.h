#pragma once

#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>
#include <Meta/Annotations.h>

namespace rocks {

// 경로 추종 subobject(pathFollowing)의 생성 형을 CrowdFollowingComponent로 바꾼 AI 컨트롤러다(UE
// ADetourCrowdAIController — Docs/Design/EngineRuntime 42.23절). 빙의하면 경로 추종이 crowd에
// 등록하고, AI 이동(MoveTo·MoveToLocation·MoveToActor, BT MoveTo, AiTaskMoveTo)은 crowd 조향으로
// 간다. 빙의를 풀면 crowd에서 빠지고 다시 빙의하면 다시 등록한다. 나머지는 AiController와 같다.
//
// 사용 예(군중 속을 서로 피해 걷는 AI):
//   auto controller = world.SpawnActor<CrowdAiController>();
//   world.With<CrowdAiController>(controller.Value(), [&](CrowdAiController& value) noexcept {
//       (void)value.Possess(pawn);                 // crowd에 등록한다
//       (void)value.MoveToLocation(goal);          // crowd가 길을 따라 회피하며 간다
//   });
//
// crowd 설정(회피 품질·분리 가중치 등)은 경로 추종 컴포넌트(PathFollowingHandle()의
// CrowdFollowingComponent)에서 바꾼다. 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, SubobjectClass(pathFollowing = "::rocks::CrowdFollowingComponent"))
class ROCKS_GAMEPLAY_API CrowdAiController : public AiController {
    ROCKS_GENERATED_BODY()

public:
    using AiController::AiController;
};

} // namespace rocks
