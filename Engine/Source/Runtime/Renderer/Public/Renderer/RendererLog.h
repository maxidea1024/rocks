#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::render {

// Renderer 모듈의 로그 카테고리다(Docs/Design/LoggingSystem.ko.md 13절). 장면 변경 목록의 계약
// 위반(무시한 명령)과 렌더러 프레임 오류를 기록한다.
//
// 사용 예:
//   Log::Error(LogRenderer, "Render scene {Command} ignored: {Reason}", command, reason);
inline constexpr LogCategory LogRenderer{"Renderer"};

} // namespace rocks::render
