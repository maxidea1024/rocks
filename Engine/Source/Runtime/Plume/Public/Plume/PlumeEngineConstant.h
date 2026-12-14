#pragma once

#include <Core/Text/StringView.h>

// 엔진 상수 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 4, UE
// FNiagaraConstants SystemParameters 원소). 런타임이 실행마다 값을 채우는 외부 상수이고 컴파일러는
// 같은 이름을 다른 타입으로 읽는 스크립트를 거부한다.
//
// 사용 예:
//   const PlumeEngineConstant* constant = FindPlumeEngineConstant("Engine.DeltaTime");
//   // constant->typeName == "float"
namespace rocks {

struct PlumeEngineConstant {
    // 매개변수 이름(UE 이름 그대로 — 예 "Engine.Owner.Position").
    StringView name;
    // 타입 등록표 이름(PlumeTypeRegistry::Find로 찾는다). 엔진 타입(PlumeEngineTypes.h)은
    // PlumeEngineConstantType이 처음 쓸 때 등록한다.
    StringView typeName;
};

} // namespace rocks
