#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스트리밍 기술자 행이 나타내는 것이다(Docs/Design/WorldStreaming 2.5절).
ROCKS_ENUM()
enum class StreamingDescriptorKind : uint8 {
    // Level의 저장 Actor 하나다.
    Actor = 0,
    // 배치 기록 원소 하나다(펼친 Actor는 자기 행이 없다).
    Placement = 1
};

} // namespace rocks
