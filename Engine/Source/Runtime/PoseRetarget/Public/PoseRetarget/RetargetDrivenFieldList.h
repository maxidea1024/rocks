#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// step의 정의가 매 프레임 바꿔도 된다고 알리는 칸이다(Docs/Design/PoseRetarget 5.2절). 벡터 칸을
// 적으면 그 성분도 된다. 글자는 정적이어야 한다.
struct RetargetDrivenFieldList {
    // 정의에서 시작하는 경로다. 예: settings.alpha, settings.localOffset. isEnabled는 적지 않아도
    // 된다.
    Span<const StringView> step = {};
    // settings.chains의 줄에서 시작하는 경로다. 예: alpha.
    Span<const StringView> row = {};
};

} // namespace rocks
