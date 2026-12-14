#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskMoveTo.h>

namespace rocks {

// 경로 찾기 없이 목표로 곧장 가는 MoveTo다(UE UBTTask_MoveDirectlyToward — Docs/Design/AiRuntime
// 8.12절). 나머지는 BtTaskMoveTo와 같다.
//
// 사용 예:
//   BtTaskMoveDirectlyToward& move = *assets.Get<BtTaskMoveDirectlyToward>(node);
//   move.blackboardKey.selectedKeyName = targetName;
ROCKS_CLASS()
class ROCKS_AI_API BtTaskMoveDirectlyToward : public BtTaskMoveTo {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskMoveDirectlyToward(Allocator& allocator) noexcept;
};

} // namespace rocks
