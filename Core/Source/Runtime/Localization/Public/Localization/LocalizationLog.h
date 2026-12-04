#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 지역화의 로그 카테고리다. 번역이 낡았거나 없어 원문으로 보이는 일(ResolveLocalizedText)을 남긴다.
//
// 사용 예:
//   Log::Warning(LogLocalization, "Text '{Key}' has a stale translation in {Culture}", key,
//   culture);
inline constexpr LogCategory LogLocalization{"Localization"};

} // namespace rocks
