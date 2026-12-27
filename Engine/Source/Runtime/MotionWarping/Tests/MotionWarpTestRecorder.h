#pragma once

#include "MotionWarpTestEvent.h"

#include <MotionWarping/MotionWarpObserver.h>

namespace rocks::motion_warp_test {

// 알림을 받은 차례로 적어 두고, 시험이 하나씩 꺼내 본다.
class EventRecorder final : public MotionWarpObserver {
public:
    static constexpr uint32 MaxEvents = 32;

    void OnWindowBegan(uint32 step) noexcept override {
        Add({step, true});
    }

    void OnWindowEnded(uint32 step, MotionWarpWindowEnd reason) noexcept override {
        Add({step, false, reason});
    }

    void OnPointBoneMissing(uint32) noexcept override {
        ++missingBones;
    }

    // 다음 알림이 step의 시작인지, 또는 reason으로 끝난 것인지 보고 넘어간다.
    bool Began(uint32 step) noexcept;
    bool Ended(uint32 step, MotionWarpWindowEnd reason) noexcept;

    // 남은 알림이 없는지다.
    bool IsDone() const noexcept {
        return read_ == count_;
    }

    uint32 missingBones = 0;

private:
    void Add(const WindowEvent& event) noexcept;

    WindowEvent events_[MaxEvents];
    uint32 count_ = 0;
    uint32 read_ = 0;
};

} // namespace rocks::motion_warp_test
