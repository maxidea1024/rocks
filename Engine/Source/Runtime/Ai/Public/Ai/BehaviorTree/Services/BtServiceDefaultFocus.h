#pragma once

#include <Ai/BehaviorTree/Services/BtServiceBlackboardBase.h>

namespace rocks {

// 활성된 동안 AiController focus를 blackboard 대상(Actor 또는 위치)에 두는 service다(UE
// UBTService_DefaultFocus — Docs/Design/AiRuntime 8.13절). key 값이 바뀌면 focus를 다시 두고,
// 비활성되면 자기가 둔 focus만 지운다. Tick하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtServiceDefaultFocus : public BtServiceBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtServiceDefaultFocus(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

protected:
    // focus 칸이다(UE FocusPriority — 세부 창에 없다, 파생이 정한다. 기본
    // AiFocusPriority::Default).
    ROCKS_NATIVE() uint8 focusPriority_ = 0;
};

} // namespace rocks
