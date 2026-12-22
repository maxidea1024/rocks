#pragma once

#include <Core/Optional.h>
#include <Object/PropertyBag.h>
#include <StateTree/Execution/StateTreeStartStateOverride.h>

namespace rocks {

// Start 인자다(UE FStateTreeExecutionContext::FStartParameters — Docs/Design/StateTree 5.2·8.5절).
// 저장하지 않는 실행 인자다.
//
// 사용 예:
//   StateTreeStartParameters parameters;
//   parameters.startState = StateTreeStartStateOverride{combatTag};
//   StateTreeExecutionContext(data, &world.Tags()).Start(parameters);
struct StateTreeStartParameters {
    // 비면 Root에서 시작한다.
    Optional<StateTreeStartStateOverride> startState;
    // 이 실행이 쓸 전역 매개변수다(UE GlobalParameters). Start가 사본을 만들므로 부른 뒤 놓아도
    // 된다. 배치가 template의 DefaultParameters와 같아야 한다(그 사본을 고쳐 준다). 다르면 Error 뒤
    // 기본값으로 시작한다. nullptr이면 기본값이다.
    const PropertyBag* globalParameters = nullptr;
};

} // namespace rocks
