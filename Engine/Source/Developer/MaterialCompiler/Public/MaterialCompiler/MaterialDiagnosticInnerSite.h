#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialInnerSite.h>

namespace rocks::material {

// 함수 안에서 난 진단 하나의 안쪽 자리다.
struct MaterialDiagnosticInnerSite {
    // MaterialTranslation::diagnostics의 번호다.
    uint32 diagnostic = 0;
    MaterialInnerSite site;
};

} // namespace rocks::material
