#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 편집 패키지를 열고 닫는 일의 로그 카테고리다. 임포트는 LogAssetImport를 쓴다.
inline constexpr LogCategory LogAssetDatabase{"Asset.Database"};

} // namespace rocks
