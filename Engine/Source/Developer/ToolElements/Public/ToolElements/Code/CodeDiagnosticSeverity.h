#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 진단의 심각도다. 뒤로 갈수록 심하다.
enum class CodeDiagnosticSeverity : uint8 {
    Info,
    Warning,
    Error
};

} // namespace rocks::ui
