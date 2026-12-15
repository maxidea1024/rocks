#pragma once

#include <Ai/AiEqsDefaults.h>
#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.h>
#include <Ai/Eqs/EnvQueryParametrizedRequest.h>

namespace rocks {

// EQS 질의를 돌려 결과 0번 item을 blackboard key에 쓰고 끝나는 task다(UE UBTTask_RunEQSQuery —
// Docs/Design/AiRuntime 13.8절). 질의가 끝나면 AI 메시지 QueryFinished(요청 id = 질의 id + 1 —
// 13.6절)로 끝나고, 중단하면 질의를 중단한다. key filter는 없다(UE — 저장하지 못하는 key 종류는
// 실행 Warning).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskRunEqsQuery : public BtTaskBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRunEqsQuery(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 돌릴 질의와 매개변수다(UE EQSRequest).
    ROCKS_PROPERTY(Edit, Category = "EQS") EnvQueryParametrizedRequest eqsRequest;
    // 질의가 실패하면 key를 지운다(UE bUpdateBBOnFail).
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Clear the blackboard key when the query fails.")
    bool updateBlackboardOnFail = AiEqsDefaults::ClearBlackboardEntryOnBtEqsFail;
};

} // namespace rocks
