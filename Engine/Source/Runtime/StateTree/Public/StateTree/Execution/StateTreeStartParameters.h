#pragma once

#include <Base/Types.h>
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
    // 실행 난수의 seed다(UE RandomSeed — 전환 지연의 편차, 무작위 선택, Random condition과 노드의
    // Random()이 쓴다). 같은 seed와 같은 입력이면 같은 결과다. 비면 StateTreeDefaultRandomSeed라
    // 모든 instance가 같은 순서로 움직인다. instance마다 다르게 하려면 액터의 안정 id처럼 실행마다
    // 같은 값에서 만들어 준다(SRD66).
    Optional<uint64> randomSeed;
};

} // namespace rocks
