#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// Rocks Strata 호스트의 로그 카테고리다(부트 순서 — 셸 모듈 적재 실패, 셰이더 호스트 실패).
inline constexpr LogCategory LogRocksStrata{"RocksStrata"};

} // namespace rocks::editor
