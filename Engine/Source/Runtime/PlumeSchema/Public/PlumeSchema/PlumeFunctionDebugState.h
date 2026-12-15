#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeEngineTypes.h>

namespace rocks {

// 호출 노드의 디버그 그리기 상태다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE
// ENiagaraFunctionDebugState).
ROCKS_ENUM()
enum class PlumeFunctionDebugState : uint8 {
    // 디버그 그리기 없음(UE 기본).
    NoDebug = 0,
    // 기본 디버그 그리기.
    Basic = 1,
};

// 컴파일 상수 Function.DebugState 값(Plume 엔진 상수 표)과 같아야 한다.
static_assert(static_cast<int32>(PlumeFunctionDebugState::NoDebug) ==
              PlumeFunctionDebugStateNoDebug);
static_assert(static_cast<int32>(PlumeFunctionDebugState::Basic) == PlumeFunctionDebugStateBasic);

} // namespace rocks
