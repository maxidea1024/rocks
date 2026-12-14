#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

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

} // namespace rocks
