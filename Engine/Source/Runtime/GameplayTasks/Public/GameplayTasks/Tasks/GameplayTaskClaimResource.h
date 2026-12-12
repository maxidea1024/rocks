#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskResourceId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 자원을 주장만 하는 task다(UE UGameplayTask_ClaimResource — Docs/Design/AiRuntime 7.6절). 끝낼
// 때까지 주장 자원을 쥐어 낮은 우선순위 task를 멈춘다(AiController ClaimTaskResource가 쓴다).
//
// 사용 예:
//   auto claim = GameplayTaskClaimResource::ClaimResource(
//       world, controller, AiResourceLogic, AiTaskPriority::High, Name());
//   if (claim) { claim.Value()->ReadyForActivation(); }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYTASKS_API GameplayTaskClaimResource final : public GameplayTask {
public:
    explicit GameplayTaskClaimResource(Allocator& allocator) noexcept : GameplayTask(allocator) {
    }

    // owner·우선순위로 InitTask한 뒤 자원 하나를 주장한다(UE ClaimResource). 오류: 범위 밖 자원은
    // InvalidArgument, 그 밖에는 Create·InitTask 오류다.
    static Result<SharedPtr<GameplayTaskClaimResource>>
    ClaimResource(World& world, ObjectHandle owner, GameplayTaskResourceId resource, uint8 priority,
                  Name instanceName) noexcept;
    // 자원 집합을 주장한다(UE ClaimResources). 오류: 빈 집합은 InvalidArgument(UE null).
    static Result<SharedPtr<GameplayTaskClaimResource>>
    ClaimResources(World& world, ObjectHandle owner, GameplayResourceSet resources, uint8 priority,
                   Name instanceName) noexcept;

    StringView DebugName() const noexcept override {
        return "GameplayTaskClaimResource";
    }
};

} // namespace rocks
