#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackSnapTime.h>

namespace rocks::ui {

class TimeScale;

// 끄는 항목이 붙은 자리다.
struct TrackSnap {
    // 처음 자리에서 옮길 시간이다.
    double seconds = 0;
    // 붙은 시간이다.
    double time = 0;
    // 항목의 뒤 끝이 붙었는지다. 아니면 처음이다.
    bool isEnd = false;
};

// 누른 항목을 start에서 seconds만큼 옮길 때 붙을 시간을 찾는다(Docs/Design/UiToolkit 53.12.8절).
// 막대의 몸이면 두 끝 가운데 가까운 쪽이다. reach(초)보다 가깝고 프레임에 맞춘 자리보다 멀지 않아야
// 붙는다. 자르다가 한 프레임보다 짧아지는 자리에는 붙지 않는다. 없으면 비어 있다.
Optional<TrackSnap> FindTrackSnap(Span<const TrackSnapTime> times, const TrackItemPlace& start,
                                  TrackItemPart part, double seconds, double reach,
                                  const TimeScale& scale) noexcept;

} // namespace rocks::ui
