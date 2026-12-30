#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 그래프 입력 노드의 사용 방식이다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE
// ENiagaraInputNodeUsage — UE의 숨김 Undefined는 두지 않는다).
ROCKS_ENUM()
enum class PlumeInputUsage : uint8 {
    // 모듈 입력 매개변수(UE 기본).
    Parameter = 0,
    // 입자 속성.
    Attribute = 1,
    // 시스템 상수(시간·엔진 값).
    SystemConstant = 2,
    // 컴파일러가 채우는 상수.
    TranslatorConstant = 3,
    // 즉시 상수 매개변수(5.4절).
    RapidIterationParameter = 4,
};

} // namespace rocks
