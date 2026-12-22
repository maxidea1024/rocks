#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeUniformSource.h>

// 읽은 컴파일 결과의 시스템 단계 인스턴스 매개변수 하나다(Docs/Design/Plume/08-Simulation/
// 08.15-Pu5aInstanceParameters.ko.md 8.15.4절 — PUD130). 매개변수는 데이터셋 1의 입력 열이다. 열
// 자리는 스크립트의 parameterLayout에서 같은 차례의 변수다. 실행 전에 인스턴스마다 source가
// 가리키는 값을 그 인스턴스 행에 옮긴다.
// - source: 값 근원이다(Engine·User·Unbound만 — index 뜻은 PlumeUniformSource, User는 userNames
//   번호).
//
// 사용 예:
//   for (usize index = 0; index < script.parameters.Size(); ++index) {
//       const PlumeDataSetVariable column = script.parameterLayout.Variable(int32(index));
//       FillRows(script.parameters[index].source, column);
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct PlumeCompiledParameterData {
    explicit PlumeCompiledParameterData(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    PlumeUniformSource source;
};

} // namespace rocks
