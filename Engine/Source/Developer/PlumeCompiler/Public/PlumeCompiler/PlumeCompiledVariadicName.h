#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 단계 스크립트 외부 함수 선언의 가변 핀 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절 — 형식에서는 PlumeCompiledVariadicPin).
// - name: 노드 핀 이름(출력의 "#Out" 없는 이름)이다. 요청 등록표 pool의 이름이다.
// - type: 핀 타입이다.
//
// 사용 예:
//   for (const PlumeCompiledVariadicName& pin : external.variadicInputs) { ... }
//
// 수명: 값 타입이다.
struct PlumeCompiledVariadicName {
    Name name;
    PlumeTypeId type;
};

} // namespace rocks
