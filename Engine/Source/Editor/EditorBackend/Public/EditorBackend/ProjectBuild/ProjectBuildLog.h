#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 프로젝트 다시 빌드(Docs/Design/RocksStrata 30.4절 7 ST7d2)의 로그 카테고리다. 빌드 도구의 출력
// 줄과 시작·끝 결과를 남긴다.
//
// 사용 예:
//   Log::Info(LogProjectBuild, "{Line}", line);
inline constexpr LogCategory LogProjectBuild{"ProjectBuild"};

} // namespace rocks::editor
