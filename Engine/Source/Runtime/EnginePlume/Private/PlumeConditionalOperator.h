#pragma once

#include <Base/Types.h>

namespace rocks {

// SpawnConditional의 비교 연산자다(UE ENiagaraConditionalOperator — 이름·차례 그대로, Docs/Design/
// Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). [입력] [연산자] [채널 값]
// 으로 읽는다. 값은 Plume enum `PlumeConditionalOperator`의 VM 값이다. 모르는 값은 맞지 않음이다.
enum class PlumeConditionalOperator : int32 {
    Equals = 0,
    NotEqual = 1,
    LessThan = 2,
    LessThanOrEqual = 3,
    GreaterThan = 4,
    GreaterThanOrEqual = 5,
};

} // namespace rocks
