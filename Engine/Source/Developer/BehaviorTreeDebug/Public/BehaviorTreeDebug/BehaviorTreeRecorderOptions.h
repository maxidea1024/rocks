#pragma once

#include <Base/Types.h>

namespace rocks {

// BehaviorTreeRecorder의 메모리 상한이다(Docs/Design/AiRuntime 17.3절). 상한은 1 이상이다.
struct BehaviorTreeRecorderOptions {
    // UE UBehaviorTreeComponent::MaxDebuggerSteps다.
    static constexpr usize DefaultStepsPerComponent = 100;
    static constexpr usize DefaultTotalSteps = 20000;
    static constexpr usize DefaultComponents = 1024;
    // component가 많아도 component마다 이만큼은 남긴다.
    static constexpr usize MinStepsPerComponent = 10;

    // component 하나의 단계 수다. 넘으면 오래된 것부터 버린다.
    usize stepsPerComponent = DefaultStepsPerComponent;
    // 모든 component의 단계 수다. component 수로 똑같이 나눈 몫(MinStepsPerComponent 이상)이
    // stepsPerComponent보다 작으면 그 몫을 쓴다.
    usize totalSteps = DefaultTotalSteps;
    // component 수다. 넘으면 마지막 단계가 가장 오래된 것을 버린다.
    usize components = DefaultComponents;
};

} // namespace rocks
