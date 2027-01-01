#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 미리 만들기의 차례다(Docs/Design/PipelinePrewarm 5.3절). 앞의 것을 먼저 만들고, 같은 차례끼리는
// 받은 순서다.
enum class PipelinePriority : uint8 {
    // 지금 이것을 기다리는 물체가 있다.
    Required,
    // 곧 쓸 것으로 보인다(기록 파일).
    Normal,
    // 쓰지 않을 수도 있다(보기 모드, 에디터 pass).
    Low
};

inline constexpr usize PipelinePriorityCount = 3;

} // namespace rocks::render
