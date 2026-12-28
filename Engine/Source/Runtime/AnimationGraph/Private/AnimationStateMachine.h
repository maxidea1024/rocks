#pragma once

#include <AnimationGraph/AnimationProgramIndex.h>
#include <AnimationGraph/AnimationValueRef.h>
#include <AnimationGraph/Nodes/AnimationNodeEasing.h>
#include <AnimationGraph/Nodes/AnimationTransitionMode.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

// 실행하는 상태 기계의 자료다(Docs/Design/AnimationGraph 16.6절). 속성은 노드의 readSettings가,
// 나머지는 AnimationProgramLinker가 채운다. 프로그램의 메모리에 있고 여러 캐릭터가 함께 읽는다.
namespace rocks {

struct AnimationCondition {
    AnimationValueRef value;
    // 먼저 계산할 명령이다.
    Span<const uint32> required;
};

// 상태나 분기점 하나다. 두 노드의 Settings이기도 하다.
struct AnimationMachineState {
    Name name;
    bool isJunction = false;
    bool alwaysResetOnEntry = false;
    Name enteredEvent;
    Name exitedEvent;
    Name fullyBlendedInEvent;
    Name fullyBlendedOutEvent;

    // 상태 기계 노드의 pose 입력 번호다. 분기점에는 뜻이 없다.
    uint32 input = 0;
    // 분기점만 쓴다.
    AnimationCondition condition;
    // 나가는 전이다. 보는 순서다.
    Span<const uint32> outgoing;
    // 이 상태의 재생이다(16.8절). pose 노드의 번호이고 커지는 순서다.
    Span<const uint32> players;
};

// 전이 하나다. 전이 노드의 Settings이기도 하다.
struct AnimationMachineTransition {
    AnimationTransitionMode mode = AnimationTransitionMode::Standard;
    bool automatic = false;
    bool allowSelf = false;
    bool onlyWhenActive = false;
    // 초다. 음수면 뜻이 없다.
    float automaticTriggerSeconds = -1.0f;
    float minSecondsBeforeReentry = -1.0f;
    // 비어 있으면 보지 않는다.
    Name requiredSyncGroup;
    // 섞는 시간(초)이다.
    float seconds = 0.0f;
    animation_nodes::EasingSettings easing;
    // 비어 있어도 된다.
    Name boneProfile;
    Name startedEvent;
    Name endedEvent;
    Name interruptedEvent;

    uint32 target = 0;
    // 자동 전이는 쓰지 않는다.
    AnimationCondition condition;
    // 전이 그래프의 결과를 받는 상태 기계 노드의 pose 입력이다. Custom만 갖는다.
    uint32 input = NoAnimationInput;
    // 전이 그래프의 pose 노드다. 번호가 커지는 순서다.
    Span<const uint32> nodes;
    // 전이 그래프가 떠나는 자세와 들어가는 자세를 읽는지다.
    bool readsSource = false;
    bool readsTarget = false;
};

// 상태 기계 하나다. 상태 기계 노드의 Settings이기도 하다.
struct AnimationStateMachine {
    Name name;
    uint32 maxTransitionsPerFrame = 1;
    bool skipFirstTransition = true;
    bool resetOnRelevant = true;
    uint32 maxRequests = 0;

    // AnimationGraphProgram::Machines의 번호다.
    uint32 index = 0;
    uint32 entry = 0;
    // 분기점의 수다.
    uint32 junctionCount = 0;
    Span<const AnimationMachineState> states;
    Span<const AnimationMachineTransition> transitions;
};

} // namespace rocks
