#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

// 읽은 시스템 컴파일 결과의 포트 함수 specifier 값 하나다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.8절 — 형식 구역 PortBindings). 서명 차례의 key와 그 값(노드가
// 주지 않았으면 서술 기본값)이다. 실행 결합(PU8d)이 결합 함수를 고를 때 읽는다.
//
// 사용 예:
//   for (const PlumeCompiledSpecifierData& specifier : external.specifiers) {
//       if (specifier.key.View() == "Mode") { /* specifier.value */ }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledSpecifierData {
    explicit PlumeCompiledSpecifierData(Allocator& allocator) noexcept
        : key(allocator), value(allocator) {
    }

    String key;
    String value;
};

} // namespace rocks
