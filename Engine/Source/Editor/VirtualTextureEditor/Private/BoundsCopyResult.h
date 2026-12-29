#pragma once

#include <Base/Types.h>

#include "BoundsCopyProblem.h"

namespace rocks::editor {

// 변환 옮기기 한 번의 결과다. problem이 None이 아니면 아무것도 바꾸지 않았다.
struct BoundsCopyResult {
    BoundsCopyProblem problem = BoundsCopyProblem::None;
    // 크기를 알아내지 못해 세지 않은 메시 에셋의 수다.
    usize unreadMeshes = 0;
};

} // namespace rocks::editor
