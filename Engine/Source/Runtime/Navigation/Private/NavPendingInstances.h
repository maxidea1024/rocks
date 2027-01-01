#pragma once

#include "NavNoticeOrigin.h"

#include <Base/Types.h>

namespace rocks::navigation {

// 다음 처리에서 표면을 다시 만들 인스턴스 메시 하나다(Docs/Design/Navigation 13.3절).
struct NavPendingInstances {
    // 모인 통지를 합친 출처다.
    NavNoticeOrigin origin;
    // 고정할 형상이면 그 편입 통지의 출처다.
    NavNoticeOrigin frozenOrigin;
    // 이 대기에서 바로 쌓은 영역 수다(부분 바뀜).
    usize areas = 0;
    // 무엇이 바뀌었는지 모른다. 처리할 때 앞뒤 표면을 견줘 영역을 쌓는다.
    bool whole = false;
    // DynamicModifiersOnly나 레벨 데이터 모드가 고정할 형상이다. 고정할지는 통지 때 정한다.
    bool freezes = false;
    // 할당에 실패해 남았음을 알렸다.
    bool warned = false;
};

} // namespace rocks::navigation
