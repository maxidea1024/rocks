#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 새 프로젝트 만들기의 단계다(NewProjectJob).
enum class NewProjectJobState : uint8 {
    Idle,
    // `new-project`가 돈다.
    Creating,
    // 만든 프로젝트의 Visual Studio 프로젝트 파일을 만든다(Windows만).
    GeneratingFiles,
    // 만든 프로젝트의 Editor 타깃을 빌드한다.
    Building,
    // 끝이다: 만들고 빌드했다, 도구가 실패했다, 취소했다.
    Succeeded,
    Failed,
    Cancelled,
};

} // namespace rocks::editor
