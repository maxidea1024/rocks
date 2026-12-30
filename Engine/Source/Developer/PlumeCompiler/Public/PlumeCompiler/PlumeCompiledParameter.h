#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

// 시스템 단계 스크립트가 읽는 인스턴스 매개변수 하나다(Docs/Design/Plume/08-Simulation/
// 08.15-Pu5aInstanceParameters.ko.md 8.15.3절 — PUD130). 매개변수는 데이터셋 1의 입력 열이다.
// 목록 차례로 열을 놓는다(타입 layout의 float 성분 → int32 성분, half 없음). 런타임은 실행 전에
// 인스턴스마다 근원 값을 그 행에 옮긴다. name은 읽은 이름 원문이다(같은 이름 비교는
// NameTextEquals — ASCII 대소문자 무시).
//
// 사용 예:
//   for (const PlumeCompiledParameter& parameter : compiled.parameters) {
//       AddColumns(parameter.name.View(), parameter.type);
//   }
namespace rocks {

struct PlumeCompiledParameter {
    explicit PlumeCompiledParameter(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
};

} // namespace rocks
