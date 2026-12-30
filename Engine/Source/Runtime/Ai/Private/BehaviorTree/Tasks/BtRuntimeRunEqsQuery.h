#pragma once

#include "../BtEqsQueryMemory.h"
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Ai/Eqs/EnvQueryPreparedRequest.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks {

class EnvQueryResult;
class World;

// BtTaskRunEqsQuery 실행 노드다(UE UBTTask_RunEQSQuery — Docs/Design/AiRuntime 13.8절). 실행하면
// 질의를 내고 AI 메시지 QueryFinished(요청 id = 질의 id + 1)를 기다린다. 끝나면 결과 0번 item을
// key에 쓰고 메시지를 보낸다(성공 = 저장까지). 중단하면 질의를 중단한다.
class BtRuntimeRunEqsQuery final : public BtRuntimeTask {
public:
    BtRuntimeRunEqsQuery(EnvQueryPreparedRequest request, BlackboardKey key, bool updateOnFail,
                         String keyName, String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtEqsQueryMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtEqsQueryMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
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
