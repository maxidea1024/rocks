#pragma once

#include <Base/Types.h>

namespace rocks {

// 스트리밍 셀 하나의 지금 상태다(Docs/Design/WorldStreaming 4.4.1절). 판정이 바라는 상태는
// StreamingCellTarget이다.
enum class StreamingCellState : uint8 {
    // 아무것도 읽지 않았다.
    Unloaded,
    // 공급자가 준비하고 있다.
    Loading,
    // 준비한 레벨을 쥐고 있다. World에는 아직 없다.
    Loaded,
    // World에 편입했다.
    Activated,
    // 준비나 편입이 실패했다. 판정이 셀을 놓았다가 다시 바랄 때 다시 읽는다.
    Failed
};

} // namespace rocks
