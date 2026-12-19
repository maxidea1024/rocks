#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 재사용 viewport의 로그 카테고리다(Docs/Design/RocksStrata 37.11절). 렌더 타깃 만들기·리사이즈
// 실패와 프레임 타이머 실패를 남긴다.
inline constexpr LogCategory LogEditorViewport{"EditorViewport"};

} // namespace rocks::editor
