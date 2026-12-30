#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 에셋 임포트의 로그 카테고리다(임포터 묶음 등록 실패, 문서가 가리키는 원본 없음).
inline constexpr LogCategory LogAssetImport{"Asset.Import"};

} // namespace rocks
