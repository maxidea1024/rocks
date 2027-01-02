#pragma once

#include "NavNoticeOrigin.h"

#include <Base/Types.h>

namespace rocks::navigation {

// 다음 처리에서 표면을 다시 만들 인스턴스 메시 하나다(Docs/Design/Navigation 13.3절).
struct NavPendingInstances {
    // 모인 통지를 합친 출처다.
    NavNoticeOrigin origin;
    // 이 대기에서 바로 쌓은 영역 수다(부분 바뀜).
    usize areas = 0;
    // 무엇이 바뀌었는지 모른다. 처리할 때 앞뒤 표면을 견줘 영역을 쌓는다.
    bool whole = false;
    // 할당에 실패해 남았음을 알렸다.
    bool warned = false;
};

} // namespace rocks::navigation
