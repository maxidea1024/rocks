#pragma once

#include <Base/Types.h>
#include <WorldIntegration/Components/PoseUpdateRateParameters.h>
#include <WorldIntegration/Components/PoseUpdateStep.h>

namespace rocks {

// 화면 크기로 정한 간격에서 이번 Tick에 할 일을 고른다(Docs/Design/AnimationBudget 6.1, 6.2절).
// World를 모른다. 컴포넌트마다 하나씩 갖는다. 한 스레드에서만 부른다.
//
//   PoseUpdateRate rate;
//   PoseUpdateRate::View view;
//   view.screenSize = 0.5f;
//   view.isSeen = true;
//   const PoseUpdateStep step = rate.Advance(deltaSeconds, view, offset, {});
class ROCKS_WORLDINTEGRATION_API PoseUpdateRate {
public:
    // 앞 Tick 뒤로 들은 것과 메시의 지금 상태다.
    struct View {
        // 그려지는 메시다. 거짓이면 화면에 없는 것으로 본다.
        bool isDrawn = true;
        // 렌더 장면이 화면 크기를 알려 준 적이 있다.
        bool isMeasured = false;
        // 앞 Tick 뒤로 어느 시점에라도 들어왔다. screenSize는 그때의 크기다.
        bool isSeen = false;
        float screenSize = 0.0f;
        bool isPlayerControlled = false;
        int32 lod = 0;
    };

    // CVar가 정하는 값이다.
    struct Overrides {
        bool interpolates = true;
        bool forcesInterpolation = false;
        // 0이면 쓰지 않는다.
        int32 forcedInterval = 0;
    };

    PoseUpdateRateParameters parameters;

    // 한 Tick을 진행하고 그 Tick의 할 일을 준다. offset은 메시마다 다른 어긋남이다.
    PoseUpdateStep Advance(double deltaSeconds, const View& view, uint32 offset,
                           const Overrides& overrides) noexcept;

    // 마지막 Advance가 정한 값이다. 디버그 표시가 쓴다.
    int32 Interval() const noexcept {
        return interval_;
    }

    bool Interpolates() const noexcept {
        return interpolates_;
    }

    float ScreenSize() const noexcept {
        return screenSize_;
    }

private:
    int32 VisibleInterval(const View& view, const Overrides& overrides) const noexcept;

    double unseenSeconds_ = 0.0;
    uint32 ticks_ = 0;
    // 마지막으로 계산한 뒤로 지난 Tick의 수다.
    int32 ticksSincePose_ = 0;
    int32 interval_ = 1;
    float screenSize_ = 0.0f;
    bool interpolates_ = false;
    bool wasOnScreen_ = true;
    bool wasDrawn_ = true;
};

} // namespace rocks
