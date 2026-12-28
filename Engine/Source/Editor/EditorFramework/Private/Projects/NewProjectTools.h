#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

class ProjectBuildProcess;

// 새 프로젝트를 만들 도구를 바꿔 끼운다(self-test·시험). 셋을 모두 채운다. 글과 process는 새
// 프로젝트 창보다 오래 산다.
struct NewProjectTools {
    // SDK 빌드 도구 실행 파일과 SDK 뿌리다(FindSdkBuildTool 대신).
    StringView tool{};
    StringView sdkRoot{};
    // 도구를 돌릴 프로세스다(PlatformProjectBuildProcess 대신).
    ProjectBuildProcess* process = nullptr;
};

} // namespace rocks::editor
