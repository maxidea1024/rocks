#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeGameplayTaskBase.h>
#include <Ai/Eqs/EnvQueryPreparedRequest.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GameplayInteractions/Ai/SmartObjectMoveTarget.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/TagQuery.h>

namespace rocks {

class EnvQueryResult;
class World;

// BtTaskFindAndUseSmartObject의 실행 값이다. template과 같이 살고 바뀌지 않는다.
struct BtFindSmartObjectSettings {
    explicit BtFindSmartObjectSettings(Allocator& allocator) noexcept
        : activityRequirements(allocator), request(allocator), description(allocator) {
    }

    tags::TagQuery activityRequirements;
    SmartObjectClaimPriority claimPriority = SmartObjectClaimPriority::Normal;
    // 질의가 없으면 radius 안에서 찾는다.
    EnvQueryPreparedRequest request;
    double radius = 0.0;
    SmartObjectMoveTarget moveTo = SmartObjectMoveTarget::Entrance;
    String description;
};

struct BtFindSmartObjectMemory {
    // 기반이 첫 칸을 쓴다.
    BtGameplayTaskMemory gameplayTask;
    // 기다리는 질의다.
    int32 queryId = EnvQueryInvalidId;
};

// BtTaskFindAndUseSmartObject의 실행 노드다(Docs/Design/SmartObject 6.4절).
class BtRuntimeFindAndUseSmartObject final : public BtRuntimeGameplayTaskBase {
public:
    explicit BtRuntimeFindAndUseSmartObject(BtFindSmartObjectSettings settings) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtFindSmartObjectMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtFindSmartObjectMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

protected:
    BtNodeResult DetermineGameplayTaskResult(const AiTask& task) const noexcept override;

private:
    // pawn으로 질의를 시작한다.
    BtNodeResult StartQuery(BehaviorTreeComponent& owner, uint8* memory,
                            ObjectHandle pawn) const noexcept;
    void OnQueryFinished(World& world, ObjectHandle component,
                         const SharedPtr<EnvQueryResult>& result) const noexcept;
    // 질의 queryId를 기다리는 이 노드의 memory다. 없으면 nullptr이다.
    uint8* FindWaitingMemory(BehaviorTreeComponent& owner, int32 queryId) const noexcept;

    // pawn 둘레의 쓸 수 있는 자리를 out에 넣는다.
    Result<void> FindAround(World& world, SmartObjectSubsystem& objects, ObjectHandle pawn,
                            Array<SmartObjectSlotHandle>& out) const noexcept;
    // slots의 순서대로 예약해 본다. 하나도 예약하지 못하면 빈 값이다.
    SmartObjectClaimHandle ClaimFirst(World& world, SmartObjectSubsystem& objects,
                                      ObjectHandle pawn,
                                      Span<const SmartObjectSlotHandle> slots) const noexcept;
    // 예약한 자리를 쓰는 task를 시작한다. 시작하지 못하면 예약을 푼다.
    BtNodeResult UseClaim(BehaviorTreeComponent& owner, uint8* memory,
                          SmartObjectSubsystem& objects,
                          const SmartObjectClaimHandle& claim) const noexcept;

    BtFindSmartObjectSettings settings_;
};

} // namespace rocks
