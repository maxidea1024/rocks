#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 히스토리 걷기 스택 항목 하나다(06.12.17 PU4f2d1b). step은 노드 종류마다 다음 할 일 번호다.
struct FrontWalkStep {
    uint32 node = 0;
    uint32 step = 0;
    // MapGet 출력 하나의 기본값 핀 근원을 이미 방문했다.
    bool defaultVisited = false;
    // 호출 구간 자리(구간을 열었으면 ranges 자리 + 1, 아니면 0)다.
    uint32 range = 0;
};

} // namespace rocks::plume_compiler_detail
