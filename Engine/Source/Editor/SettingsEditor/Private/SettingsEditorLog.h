#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 설정 화면의 로그 카테고리다(Docs/Design/RocksStrata 31장). 형식을 찾지 못한 절, 층 쓰기·저장
// 실패, 가려진 쓰기를 남긴다.
inline constexpr LogCategory LogSettingsEditor{"SettingsEditor"};

} // namespace rocks::editor
