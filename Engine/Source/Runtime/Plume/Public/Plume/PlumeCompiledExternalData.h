#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledVariadicPin.h>

// 읽은 시스템 컴파일 결과의 외부 함수(포트 함수) 선언 하나다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.8절 — 형식 구역 PortBindings). 스크립트의 externals는 바이트 코드
// 외부 함수 선언과 같은 차례·같은 수이고, VM 결합(7.5절 개정)이 선언 번호마다 이 항목으로 포트
// 함수를 묶는다. 바이트 코드와의 대조(수·portSlot·이름)는 실행 결합(PU8d)이 한다.
// - port: 스크립트 ports 번호다.
// - function·functionVersion: 포트 함수 이름과 서술 판이다.
// - specifiers: 서명 차례의 모든 key와 값이다.
// - variadicInputs·variadicOutputs: 가변 핀(노드 핀 차례 — 12-GameplayIntegration/
//   12.15-Pu11c1ChannelPorts.ko.md 12.15.3절)이다. 가변 flag가 없는 함수는 비었다.
//
// 사용 예:
//   const PlumeCompiledExternalData& external = data.systemUpdate.externals[index];
//   const PlumeCompiledPortData& port = data.systemUpdate.ports[external.port];
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledExternalData {
    explicit PlumeCompiledExternalData(Allocator& allocator) noexcept
        : function(allocator), specifiers(allocator), variadicInputs(allocator),
          variadicOutputs(allocator) {
    }

    uint16 port = 0;
    String function;
    uint32 functionVersion = 0;
    Array<PlumeCompiledSpecifierData> specifiers;
    Array<PlumeCompiledVariadicPin> variadicInputs;
    Array<PlumeCompiledVariadicPin> variadicOutputs;
};

} // namespace rocks
