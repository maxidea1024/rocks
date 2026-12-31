#pragma once

#include <Base/Types.h>

namespace rocks {

// SelectNavAgent의 결과다(Docs/Design/Navigation 4.6절 NV2e). 고르기 함수는 로그를 남기지 않고
// 표지만 돌려준다 — 질의마다 부르는 쪽(World 내비게이션 시스템)이 표지별로 한 번만 Warning을
// 남긴다.
struct NavAgentSelection {
    // 고른 지원 agent 번호다(agent가 없으면 0).
    usize index = 0;
    // preferredAgent 이름이 지원 agent에 없어 크기로 골랐다.
    bool unknownName = false;
    // 반경·높이를 몰라(−1) 가장 가까운 agent를 골랐다(UE 비교식이 가장 작은 agent를 고른다).
    bool unknownSize = false;
    // 고를 agent가 없다(켜진 agent가 없음 — 12.3절 규칙 1). index는 0이다.
    bool none = false;
};

} // namespace rocks
