#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// Rocks Strata 셸의 로그 카테고리다(Docs/Design/RocksStrata 16장). 장치·렌더 lane·창 조립 실패와 셸
// self-test 결과를 남긴다.
//
// 사용 예:
//   Log::Error(LogEditorFramework, "The main window could not be created ({Error})", name);
inline constexpr LogCategory LogEditorFramework{"EditorFramework"};

} // namespace rocks::editor
