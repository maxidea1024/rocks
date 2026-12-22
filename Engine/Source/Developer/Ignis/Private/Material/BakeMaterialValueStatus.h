#pragma once

#include <Base/Types.h>

namespace rocks::bake_material {

// BuildBakeMaterialValues의 결과다(할당 실패가 아닌 문제 — 추출이 IGN033으로 낸다).
enum class BakeMaterialValueStatus : uint8 {
    Ready = 0,
    // 같은 키의 파라미터 노드 값이 서로 다르다(detail 100 + ParameterConflict).
    ParameterConflict = 1,
    // 표나 참조에서 찾지 못한 파라미터·텍스처·컬렉션이 있거나 에셋을 읽지 못했다(detail 3).
    LinkFailed = 2
};

} // namespace rocks::bake_material
