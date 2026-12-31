#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 에셋 타입 hook 등록의 로그 카테고리다(플러그인 hook 묶음의 등록 실패).
inline constexpr LogCategory LogAssetTypeHook{"Asset.TypeHook"};

} // namespace rocks
