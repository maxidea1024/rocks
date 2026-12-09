#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// LevelEditor의 로그 카테고리다(Docs/Design/RocksStrata 24장). 패널 등록·Outliner 모델 만들기
// 실패와 self-test 검사 결과를 남긴다.
inline constexpr LogCategory LogLevelEditor{"LevelEditor"};

} // namespace rocks::editor
