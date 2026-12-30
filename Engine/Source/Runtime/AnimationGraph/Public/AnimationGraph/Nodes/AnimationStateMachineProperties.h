#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상태 기계 노드의 속성이다(Docs/Design/AnimationGraph 6.1절, UE FAnimNode_StateMachine).
ROCKS_STRUCT()
struct AnimationStateMachineProperties {
    ROCKS_GENERATED_BODY()

    // 게임 코드와 값 노드가 상태를 물을 때 쓴다. 비우거나 겹치면 컴파일하지 못한다.
    ROCKS_PROPERTY(Edit, Category = "State Machine") Name name;
    // 한 갱신에 이어서 할 수 있는 전이의 수다.
    ROCKS_PROPERTY(Edit, Category = "State Machine", DisplayName = "Max Transitions Per Frame",
                   Min = 1, Max = 64)
    uint32 maxTransitionsPerFrame = 3;
    // 첫 갱신의 전이를 섞지 않고 바로 끝낸다.
    ROCKS_PROPERTY(Edit, Category = "State Machine", DisplayName = "Skip First Update Transition")
    bool skipFirstTransition = true;
    // 쓰이지 않다가 다시 쓰이면 입구로 돌아간다.
    ROCKS_PROPERTY(Edit, Category = "State Machine", DisplayName = "Reset When Relevant")
    bool resetOnRelevant = true;
    // 쓰지 않은 채 남아 있을 수 있는 전이 요청의 수다. 0이면 요청을 받지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State Machine", DisplayName = "Max Transition Requests",
                   Min = 0, Max = 64)
    uint32 maxRequests = 32;
};

// maxTransitionsPerFrame의 상한이다.
inline constexpr uint32 AnimationMaxTransitionsPerFrame = 64;
// maxRequests의 상한이다.
inline constexpr uint32 AnimationMaxTransitionRequests = 64;

} // namespace rocks
