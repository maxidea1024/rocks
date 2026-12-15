#pragma once

#include <Base/Types.h>

namespace rocks {

// 컴파일 상수 Function.DebugState 값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 컴파일 상수, UE ENiagaraFunctionDebugState와 같은 값). 모듈 디버그
// 그리기(PU17)가 켜지기 전에는 늘 NoDebug다.
enum class PlumeFunctionDebugState : int32 {
    NoDebug = 0,
    Basic = 1,
};

} // namespace rocks
