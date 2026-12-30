#pragma once

#include <Core/Text/StringView.h>

namespace rocks::ui {

// text가 첫 키가 key인 JSON 객체로 보이는지다. 시작만 본다. 클립보드의 글이 우리 것인지 메뉴를 그릴
// 때마다 볼 때 쓴다. key는 escape가 필요 없는 글이다.
//
// 사용 예:
//   if (StartsWithJsonKey(text, "rocksCurves")) { … }   // {"rocksCurves":1,…
ROCKS_TOOLELEMENTS_API bool StartsWithJsonKey(StringView text, StringView key) noexcept;

} // namespace rocks::ui
