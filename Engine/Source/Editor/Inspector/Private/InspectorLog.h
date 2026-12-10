#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// Inspector의 로그 카테고리다(Docs/Design/RocksStrata 29장). 대상 상한·마디 상한 자르기, 읽기
// 실패, 행 생성 실패를 남긴다.
inline constexpr LogCategory LogInspector{"Inspector"};

} // namespace rocks::editor
