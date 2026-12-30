#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 지역화의 로그 카테고리다(문구 allocator·intern 표·서식 검사의 진단을 남긴다).
//
// 사용 예:
//   Log::Error(LogLocalization, "The text pattern of '{Key}' is not valid ({Error})", key,
//              ErrorCodeName(error));
inline constexpr LogCategory LogLocalization{"Localization"};

} // namespace rocks
