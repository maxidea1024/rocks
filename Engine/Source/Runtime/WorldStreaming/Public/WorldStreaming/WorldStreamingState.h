#pragma once

#include <Base/Types.h>

namespace rocks {

// World 스트리밍의 진행이다(WorldStreamingSubsystem::State).
enum class WorldStreamingState : uint8 {
    // 스트리밍하는 주 Level이 없다.
    Idle,
    // 주 Level이 편입됐고 다음 판정이 셀 표를 읽는다. 스트리밍 레벨인지도 그때 정해진다.
    Starting,
    // 셀을 판정하고 있다.
    Running,
    // 셀 표를 쓸 수 없다(Error 로그). 주 Level은 그대로이고 셀은 하나도 읽지 않는다.
    Failed
};

} // namespace rocks
