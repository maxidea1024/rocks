#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// ProjectRebuild의 상태다.
enum class ProjectRebuildState : uint8 {
    // 시작하지 않았다.
    Idle,
    // 빌드 도구가 돈다.
    Running,
    // 종료 코드 0으로 끝났다.
    Succeeded,
    // 시작하지 못했거나, 0이 아닌 코드로 끝났거나, 비정상으로 끝났다(FailureText).
    Failed,
    // Cancel로 끝냈다.
    Cancelled,
};

} // namespace rocks::editor
