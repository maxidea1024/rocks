#pragma once

#include <Core/Optional.h>
#include <StateTree/Execution/StateTreeStartStateOverride.h>

namespace rocks {

// Start 인자다(UE FStateTreeExecutionContext::FStartParameters 중 SR1c 칸 — Docs/Design/StateTree
// 5.2절). 저장하지 않는 실행 인자다.
//
// 사용 예:
//   StateTreeStartParameters parameters;
//   parameters.startState = StateTreeStartStateOverride{combatTag};
//   StateTreeExecutionContext(data, &world.Tags()).Start(parameters);
struct StateTreeStartParameters {
    // 비면 Root에서 시작한다.
    Optional<StateTreeStartStateOverride> startState;
};

} // namespace rocks
