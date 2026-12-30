#pragma once

#include <Core/Time/DateTime.h>

namespace rocks {

// 이미 벽시계(지역) 시각인 서식 인자다(UE FText::GetInvariantTimeZone 자리 —
// Docs/Design/Localization 5.7절). 서식 인자로 넘긴 DateTime은 UTC라서 보일 때 OS 지역 시각으로
// 바뀌지만, 이 값은 바꾸지 않고 그대로 보인다. 게임 안 달력처럼 현실의 시간대가 없는 시각이나 이미
// TryToLocal로 바꾼 값에 쓴다. 저장한 UTC 시각은 DateTime 그대로 넘긴다.
//
// 사용 예:
//   Text day = Loc("Game.Day", "{Day, date, long}").Format({{"Day", TextWallClock{worldTime}}});
struct TextWallClock {
    DateTime time{};
};

} // namespace rocks
