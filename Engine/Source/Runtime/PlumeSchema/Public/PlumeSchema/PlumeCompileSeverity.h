#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴파일 메시지 수준이다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE
// FNiagaraCompileEventSeverity).
ROCKS_ENUM()
enum class PlumeCompileSeverity : uint8 {
    Log = 0,
    Display = 1,
    Warning = 2,
    Error = 3,
};

} // namespace rocks
