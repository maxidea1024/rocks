#pragma once

#include "BakeMaterialScan.h"

#include <Base/Types.h>

namespace rocks::bake_material {

enum class BakeTranslationProblemKind : uint8 {
    // 번역하지 못했다. code는 번역 진단의 번호이고, 진단이 없으면 0이다.
    Failed = 0,
    // 런타임 가상 텍스처를 읽는 노드가 비어 있을 때의 상수를 냈다. 구운 색이 보이는 색과 다르다.
    // 평가는 할 수 있다. 정점을 옮기는 데만 쓰는 노드도 들어온다.
    VirtualTextureUnavailable = 1,
    // 번역이 모은 참조 밖의 에셋에 기댔다.
    UndeclaredDependency = 2,
    // 평가할 수 없는 연산이나 문맥 값이다.
    Unsupported = 3,
    // 모듈이 계약을 어겼다.
    Contract = 4
};

// 번역에서 찾은 문제 하나다. 원인 노드는 site.node다.
struct BakeTranslationProblem {
    BakeTranslationProblemKind kind = BakeTranslationProblemKind::Failed;
    uint32 code = 0;
    BakeScanSite site;
};

} // namespace rocks::bake_material
