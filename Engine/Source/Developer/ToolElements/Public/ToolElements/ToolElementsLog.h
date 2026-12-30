#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::ui {

// 도구 UI 부품 모듈의 로그 카테고리다(Docs/Design/RocksStrata 5장). 독의 여러 창 동작(탭 띄우기·
// 끌기 미리보기 실패) 같은 부품의 진단을 남긴다.
//
// 사용 예:
//   Log::Warning(LogToolElements, "The tab could not float into a window ({Error})", name);
inline constexpr LogCategory LogToolElements{"ToolElements"};

} // namespace rocks::ui
