#pragma once

#include "../BtEqsQueryMemory.h"
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Ai/Eqs/EnvQueryPreparedRequest.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks {

class EnvQueryResult;
class World;

// BtServiceRunEqs 실행 노드다(UE UBTService_RunEQS — Docs/Design/AiRuntime 13.7절). tick마다 앞
// 질의가 끝났으면 새 질의를 내고, 끝나면 결과 0번 item을 key에 쓴다(실패면 updateOnFail일 때
// 지운다). relevant가 끝나면 질의를 중단한다.
class BtRuntimeRunEqsService final : public BtRuntimeService {
public:
    BtRuntimeRunEqsService(EnvQueryPreparedRequest request, BlackboardKey key, bool updateOnFail,
                           String keyName, String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtEqsQueryMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtEqsQueryMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override;
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

    // 질의가 끝났다(UE OnQueryFinished — delegate가 부른다).
    void OnQueryFinished(World& world, ObjectHandle component,
                         const SharedPtr<EnvQueryResult>& result) const noexcept;

private:
    EnvQueryPreparedRequest request_;
    BlackboardKey key_;
    bool updateOnFail_;
    String keyName_;
    String description_;
};

} // namespace rocks
