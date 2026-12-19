#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 진단의 심각도다(Docs/Design/Ignis 4.6절). Error가 하나라도 있으면 굽기 결과를 게시하지
// 않는다.
enum class IgnisDiagnosticSeverity : uint8 {
    Info,
    Warning,
    Error,
};

} // namespace rocks
