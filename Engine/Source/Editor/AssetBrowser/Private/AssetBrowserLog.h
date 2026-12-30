#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// Asset Browser의 로그 카테고리다(Docs/Design/RocksStrata 22장). 패널 등록·목록 만들기 실패와
// self-test 검사 결과를 남긴다.
inline constexpr LogCategory LogAssetBrowser{"AssetBrowser"};

} // namespace rocks::editor
