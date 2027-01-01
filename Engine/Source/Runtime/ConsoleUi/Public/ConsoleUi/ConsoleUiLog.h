#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::ui {

// 콘솔 부품 모듈의 로그 카테고리다(Docs/Design/GameConsole.ko.md 2장). 로그 목록을 만들거나 콘솔
// 이력을 읽고 쓰지 못한 까닭을 남긴다. 콘솔에 입력한 줄과 그 출력은 LogConsole이다.
//
// 사용 예:
//   Log::Warning(LogConsoleUi, "The output log could not be cleared: {Error}", name);
inline constexpr LogCategory LogConsoleUi{"ConsoleUi"};

} // namespace rocks::ui
