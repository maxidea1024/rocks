#pragma once

#include <Core/Text/Name.h>
#include <Plume/PlumeDefaultMode.h>
#include <Plume/PlumeTypeId.h>

// 그래프 하나의 스크립트 변수 기본값 모드다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md PU4f2c1, UE UNiagaraScriptVariable의 DefaultMode·DefaultBinding).
// 자산 PlumeScriptVariable을 타입 등록표로 푼 꼴이다.
// - name·binding: 요청 등록표의 이름 pool 이름이다. 찾기는 글자 byte 비교다(Rocks 매개변수 이름은
//   대소문자를 구별한다 — Name 동등 비교를 쓰지 않는다).
// - type: 열쇠의 타입이다. MapGet 출력 핀 타입과 같아야 이 항목이다.
// - binding: mode가 Binding일 때만 쓴다(빈 이름이면 Value와 같다 — UE와 같다).
//
// 사용 예:
//   const PlumeCompileVariable variables[] = {{originName, PlumeTypes::Position,
//                                             PlumeDefaultMode::Binding, simulationPositionName}};
//   request.variables = variables;
namespace rocks {

struct PlumeCompileVariable {
    Name name;
    PlumeTypeId type;
    PlumeDefaultMode mode = PlumeDefaultMode::Value;
    Name binding;
};

} // namespace rocks
