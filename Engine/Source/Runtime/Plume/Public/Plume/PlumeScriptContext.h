#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일 상수 Script.Context 값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 컴파일 상수, UE ENiagaraScriptContextStaticSwitch와 같은 값). 모듈은
// static 분기로 시스템·이미터·입자 어느 문맥에서 불렸는지 고른다.
enum class PlumeScriptContext : int32 {
    System = 0,
    Emitter = 1,
    Particle = 2,
};

} // namespace rocks
