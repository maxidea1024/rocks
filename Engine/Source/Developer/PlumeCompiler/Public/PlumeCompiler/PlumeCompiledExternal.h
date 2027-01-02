#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Plume/PlumePortSpecifierValue.h>
#include <PlumeCompiler/PlumeCompiledVariadicName.h>

// 단계 스크립트 하나의 외부 함수(포트 함수) 선언이다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.6절). 결과 externals는 IR 외부 함수 선언과 같은 차례·같은 수이고,
// VM 결합(7.5절)이 선언 번호마다 이 항목으로 포트 함수를 묶는다(specifier만 다른 두 선언은 이름으로
// 구별할 수 없다).
// - port: ports 번호(= IR 외부 함수 portSlot)다.
// - function·functionVersion: 포트 함수 이름과 서술 판(노드 판과 같다)이다.
// - specifiers: 서명 차례의 모든 key와 값이다(노드가 주지 않은 key는 서술 기본값).
// - variadicInputs·variadicOutputs: 가변 핀(노드 핀 차례 — Docs/Design/Plume/
//   12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절)이다. 목록이 다르면 다른
//   선언이다.
//
// 사용 예:
//   for (usize index = 0; index < compiled.externals.Size(); ++index) {
//       const PlumeCompiledExternal& external = compiled.externals[index];
//       // compiled.ports[external.port]의 포트 함수 external.function을 index번 선언에 묶는다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct PlumeCompiledExternal {
    explicit PlumeCompiledExternal(Allocator& allocator) noexcept
        : specifiers(allocator), variadicInputs(allocator), variadicOutputs(allocator) {
    }

    uint16 port = 0;
    Name function;
    uint32 functionVersion = 0;
    Array<PlumePortSpecifierValue> specifiers;
    Array<PlumeCompiledVariadicName> variadicInputs;
    Array<PlumeCompiledVariadicName> variadicOutputs;
};

} // namespace rocks
