#pragma once

#include <ToolElements/Time/TrackItem.h>

namespace rocks::ui {

// 끄는 항목이 붙을 시간 하나다(TrackLaneSource::ReadSnapTimes).
struct TrackSnapTime {
    double time = 0;
    // 이 시간을 가진 항목이다. 그 항목을 옮기는 동안에는 붙지 않는다. 항목의 것이 아니면 None이다.
    TrackItemId id = TrackItemId::None;
};

} // namespace rocks::ui
