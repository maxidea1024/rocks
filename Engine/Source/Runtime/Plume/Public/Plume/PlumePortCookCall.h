#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeCompiledVariadicPin.h>

namespace rocks {

// 포트 근원 하나를 부르는 컴파일된 호출 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 — 쿠킹 검사 PUD600). 시스템 쿠킹이 시스템·이미터
// 스크립트의 외부 함수 선언에서 모은다.
// - function: 포트 함수 이름이다.
// - variadicInputs·variadicOutputs: 가변 핀(노드 핀 차례)이다.
// - emitter: 이미터 slot 번호다. 시스템 스크립트는 −1이다.
// - localSpace: 그 이미터가 로컬 공간인가다(시스템 스크립트는 거짓).
//
// 사용 예(검사 함수):
//   for (const PlumePortCookCall& call : context.calls) {
//       if (call.function == "Append" && call.localSpace) { /* position 핀 Warning */ }
//   }
//
// 수명: 글과 핀은 시스템 쿠킹의 컴파일 결과를 가리킨다. 검사 함수가 도는 동안만 쓴다.
struct PlumePortCookCall {
    StringView function;
    Span<const PlumeCompiledVariadicPin> variadicInputs;
    Span<const PlumeCompiledVariadicPin> variadicOutputs;
    int32 emitter = -1;
    bool localSpace = false;
};

} // namespace rocks
