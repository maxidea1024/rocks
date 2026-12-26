#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeCompiledExternalData.h>
#include <Plume/PlumeCompiledPortData.h>

// 스크립트 하나의 포트 원소·외부 함수 선언 테이블이다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.8절 — 형식 구역 PortBindings의 스크립트 한 칸). 시스템 합성이
// 이름을 글 사본으로 바꿔 채우고(형식 쓰기가 이름 pool 없이 쓴다) 형식 쓰기가 그대로 싣는다.
//
// 사용 예:
//   for (const PlumeCompiledScriptPorts& script : compiled.portBindings) {
//       // script.ports·script.externals — 차례는 ParameterLayouts 스크립트 차례다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeCompiledScriptPorts {
    explicit PlumeCompiledScriptPorts(Allocator& allocator) noexcept
        : ports(allocator), externals(allocator) {
    }

    Array<PlumeCompiledPortData> ports;
    Array<PlumeCompiledExternalData> externals;
};

} // namespace rocks
