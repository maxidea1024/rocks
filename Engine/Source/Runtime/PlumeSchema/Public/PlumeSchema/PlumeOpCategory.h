#pragma once

#include <Base/Types.h>

namespace rocks {

// 내장 연산의 범주다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.3·6.11.4절, UE
// FNiagaraOpInfo 범주 — 이름 앞부분 "Numeric::" 등과 같다).
enum class PlumeOpCategory : uint8 {
    Numeric,
    Integer,
    Boolean,
    Matrix,
    Vector3,
    Util
};

// 범주 수다.
inline constexpr uint32 PlumeOpCategoryCount = 6;

} // namespace rocks
