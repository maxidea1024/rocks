#pragma once

#include <Ai/AiEqsDefaults.h>
#include <Ai/BehaviorTree/Services/BtServiceBlackboardBase.h>
#include <Ai/Eqs/EnvQueryParametrizedRequest.h>

namespace rocks {

// 활성된 동안 주기로 EQS 질의를 돌려 결과 0번 item을 blackboard key에 쓰는 service다(UE
// UBTService_RunEQS — Docs/Design/AiRuntime 13.7절). 앞 질의가 끝나야 새 질의를 낸다. relevant가
// 끝나면 진행 중 질의를 중단한다. key는 Actor Object·Vector만 받는다. 탐색 시작 tick은 쓰지
// 않는다(요청이 비동기다).
ROCKS_CLASS()
class ROCKS_AI_API BtServiceRunEqs : public BtServiceBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtServiceRunEqs(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    bool CanTickOnSearchStart() const noexcept override {
        return false;
    }

    // 돌릴 질의와 매개변수다(UE EQSRequest).
    ROCKS_PROPERTY(Edit, Category = "EQS") EnvQueryParametrizedRequest eqsRequest;
    // 질의가 실패하면 key를 지운다(UE bUpdateBBOnFail — 편집기가 새 노드에
    // AiSettings::clearBlackboardEntryOnBtEqsFail을 넣는다).
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Clear the blackboard key when the query fails.")
    bool updateBlackboardOnFail = AiEqsDefaults::ClearBlackboardEntryOnBtEqsFail;
};

} // namespace rocks
