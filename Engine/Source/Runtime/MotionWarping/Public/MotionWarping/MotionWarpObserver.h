#pragma once

#include <Base/Types.h>
#include <MotionWarping/MotionWarpWindowEnd.h>

namespace rocks {

// 계산하는 동안 구간에 일어난 일을 차례대로 받는다. step은 넘긴 목록에서의 자리다. 계산 도중에
// 부르므로 받은 것을 적어 두고, 게임의 처리기는 계산이 끝난 뒤에 부른다.
class MotionWarpObserver {
public:
    // 구간의 단계는 이미 정해져 있다.
    virtual void OnWindowBegan(uint32 step) noexcept = 0;
    virtual void OnWindowEnded(uint32 step, MotionWarpWindowEnd reason) noexcept = 0;
    // 기준점으로 쓸 본이 스켈레톤에 없다. root를 기준점으로 쓴다.
    virtual void OnPointBoneMissing(uint32 step) noexcept = 0;

protected:
    ~MotionWarpObserver() = default;
};

} // namespace rocks
