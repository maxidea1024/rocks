#pragma once

#include <Core/Guid.h>
#include <Ignis/BakeDiagnostic.h>

namespace rocks::bake_extract {

// 머티리얼을 번역하다 찾은 문제다. 어느 물체의 것인지는 추출마다 달라 적지 않는다. 그 머티리얼을
// 쓰는 조합이 진단으로 낸다(AddMaterialDiagnostic).
struct MaterialNote {
    IgnisDiagnosticCode code = IgnisDiagnosticCode::MaterialTranslationFailed;
    IgnisDiagnosticSeverity severity = IgnisDiagnosticSeverity::Error;
    uint64 detail = 0;
    // 원인 그래프 노드다(없으면 빈 값).
    Guid node;
};

} // namespace rocks::bake_extract
