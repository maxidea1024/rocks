#pragma once

#include <Base/Types.h>

namespace sandbox {

// 스플래시에서 주 창으로 넘기기 전에 첫 화면을 기다리는 판정이다(Docs/Design/SplashScreen 9.4절).
// 읽는 것이 없는 프레임이 requiredFrames보다 많이 이어지면 준비된 것이다. 첫 Update부터 상한이
// 지나면 준비되지 않았어도 기다리지 않는다. 끝난 판정은 바뀌지 않는다.
//
// 사용 예(프레임을 낸 뒤 한 번):
//   FirstScreenGate gate{render::MaxFrameSlots, 10 * NanosecondsPerSecond};
//   if (gate.Update(nothingLoads, platform::MonotonicNanoseconds()) !=
//       FirstScreenGate::State::Waiting) { window.ShowAndActivate(); }
//
// 스레드: 한 스레드에서만 쓴다.
class FirstScreenGate final {
public:
    enum class State : rocks::uint8 {
        // 읽는 것이 있거나, 없는 프레임이 아직 모자라다.
        Waiting,
        Ready,
        // 준비되기 전에 상한이 지났다.
        TimedOut
    };

    constexpr FirstScreenGate(rocks::uint64 requiredFrames,
                              rocks::uint64 maxWaitNanoseconds) noexcept
        : requiredFrames_(requiredFrames), maxWait_(maxWaitNanoseconds) {
    }

    // 낸 프레임 하나를 센다. nothingLoads는 그 프레임에 읽는 것이 없었는지이고 now는 단조 시계의
    // 시각(ns)이다.
    constexpr State Update(bool nothingLoads, rocks::uint64 now) noexcept {
        if (state_ != State::Waiting) {
            return state_;
        }

        if (!started_) {
            started_ = true;
            start_ = now;
        }

        frames_ = nothingLoads ? frames_ + 1 : 0;
        if (frames_ > requiredFrames_) {
            state_ = State::Ready;
        } else if (now - start_ >= maxWait_) {
            state_ = State::TimedOut;
        }

        return state_;
    }

private:
    rocks::uint64 requiredFrames_;
    rocks::uint64 maxWait_;
    rocks::uint64 start_ = 0;
    // 읽는 것 없이 이어진 프레임 수다.
    rocks::uint64 frames_ = 0;
    State state_ = State::Waiting;
    bool started_ = false;
};

} // namespace sandbox
