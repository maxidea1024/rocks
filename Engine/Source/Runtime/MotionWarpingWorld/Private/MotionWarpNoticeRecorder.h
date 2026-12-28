#pragma once

#include "MotionWarpNotice.h"
#include "MotionWarpPlayback.h"

#include <Core/Containers/Array.h>
#include <MotionWarping/MotionWarpObserver.h>

namespace rocks::detail {

// 재생 하나를 계산하는 동안 일어난 일을 notices 뒤에 적는다. 게임의 처리기는 계산이 끝난 뒤에
// 컴포넌트가 부른다.
//
// 수명: 인자보다 짧게 산다. 그동안 playback의 구간을 더하거나 빼지 않는다.
class MotionWarpNoticeRecorder final : public MotionWarpObserver {
public:
    MotionWarpNoticeRecorder(MotionWarpPlayback& playback,
                             Array<MotionWarpNotice>& notices) noexcept
        : playback_(playback), notices_(notices) {
    }

    void OnWindowBegan(uint32 step) noexcept override;
    void OnWindowEnded(uint32 step, MotionWarpWindowEnd reason) noexcept override;
    void OnPointBoneMissing(uint32 step) noexcept override;

private:
    void Add(uint32 step, const MotionWarpNotice& notice) noexcept;

    MotionWarpPlayback& playback_;
    Array<MotionWarpNotice>& notices_;
};

// step의 지금 모습이다.
MotionWarpWindowInfo DescribeMotionWarpWindow(const MotionWarpPlayback& playback,
                                              usize step) noexcept;

} // namespace rocks::detail
