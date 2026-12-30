#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 에디터 편집 기반의 로그 카테고리다(Docs/Design/RocksStrata 15장). Transaction 밖의 편집, 기록
// 실패, 대상별 적용 실패, 끝내지 않은 토큰 같은 편집 기반 진단을 남긴다.
//
// 사용 예:
//   Log::Warning(LogEditorBackend, "An edit outside a transaction is not recorded");
inline constexpr LogCategory LogEditorBackend{"EditorBackend"};

} // namespace rocks::editor
