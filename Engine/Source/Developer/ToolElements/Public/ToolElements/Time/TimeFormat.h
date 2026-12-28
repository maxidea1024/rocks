#pragma once

#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Time/FrameRate.h>
#include <ToolElements/Time/TimeDisplay.h>

namespace rocks::ui {

// 시간 눈금과 글자를 정하는 프레임 속도와 표시 방식이다(Docs/Design/UiToolkit 53.12.8절).
struct ROCKS_TOOLELEMENTS_API TimeFormat {
    TimeDisplay display = TimeDisplay::Seconds;
    // 비우면 프레임이 없는 시간이다. 이때 display는 Seconds나 Number여야 한다.
    Optional<FrameRate> rate{};

    bool IsValid() const noexcept {
        return rate || display == TimeDisplay::Seconds || display == TimeDisplay::Number;
    }

    // seconds가 놓인 프레임 번호다(내림). 계산 오차로 프레임 바로 앞에 놓인 시간은 그 프레임으로
    // 본다. 프레임 속도가 없으면 0이다.
    double FrameAt(double seconds) const noexcept;
    // 가장 가까운 프레임의 시간이다. 프레임 속도가 없으면 그대로다.
    double SnapToFrame(double seconds) const noexcept;
    // 구별할 수 있는 가장 짧은 시간이다(한 프레임, 프레임 속도가 없으면 ViewRangeMinimumSpan).
    double ShortestStep() const noexcept;

    friend bool operator==(const TimeFormat& left, const TimeFormat& right) noexcept {
        return left.display == right.display &&
               static_cast<bool>(left.rate) == static_cast<bool>(right.rate) &&
               (!left.rate || *left.rate == *right.rate);
    }
};

// seconds를 format대로 out 끝에 쓴다. resolution은 구별해야 하는 가장 짧은 시간(눈금 간격, 한
// 픽셀 등)이고 Seconds와 Number의 소수 자리를 정한다.
//
// 오류: 유효하지 않은 format이나 비유한 seconds, 0 이하인 resolution은 InvalidArgument, 할당 실패는
// OutOfMemory다.
//
// 사용 예:
//   (void)FormatTime({TimeDisplay::Seconds}, 1.5, 0.5, out);          // "1.5s"
//   (void)FormatTime({TimeDisplay::Timecode, rate}, 61.5, 1, out);    // 30 fps: "00:01:01:15"
ROCKS_TOOLELEMENTS_API Result<void> FormatTime(const TimeFormat& format, double seconds,
                                               double resolution, String& out) noexcept;

} // namespace rocks::ui
