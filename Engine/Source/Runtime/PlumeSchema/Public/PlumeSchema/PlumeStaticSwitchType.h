#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정적 분기 노드가 값을 읽는 방식이다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md,
// UE ENiagaraStaticSwitchType).
ROCKS_ENUM()
enum class PlumeStaticSwitchType : uint8 {
    // 참·거짓 두 경우(UE 기본).
    Bool = 0,
    // 0부터 caseCount - 1까지.
    Integer = 1,
    // enum 값 이름마다 한 경우.
    Enum = 2,
};

} // namespace rocks
