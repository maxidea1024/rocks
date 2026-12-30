#include "MotionWarpTestRecorder.h"

#include <TestSupport/Test.h>

namespace rocks::motion_warp_test {

void EventRecorder::Add(const WindowEvent& event) noexcept {
    REQUIRE(count_ < MaxEvents);
    events_[count_++] = event;
}

bool EventRecorder::Began(uint32 step) noexcept {
    if (read_ == count_) {
        return false;
    }

    const WindowEvent& event = events_[read_++];
    return event.began && event.step == step;
}

bool EventRecorder::Ended(uint32 step, MotionWarpWindowEnd reason) noexcept {
    if (read_ == count_) {
        return false;
    }

    const WindowEvent& event = events_[read_++];
    return !event.began && event.step == step && event.reason == reason;
}

} // namespace rocks::motion_warp_test
