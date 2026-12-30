#pragma once

#include <Base/Types.h>

namespace rocks::editor {

inline constexpr uint32 TruePeakOversampling = 4;

// 채널 하나의 표본 사이 최대를 잰다(Docs/Design/AudioSystem 3.60c.6절 — ITU-R BS.1770-4 부속서 2).
// 4배로 다시 표본화한 값의 절댓값 최대다. 표본만 보면 놓치는 봉우리를 찾는다. 한 스레드에서만 쓴다.
//
// 사용 예:
//   SoundTruePeak peak;
//   peak.Process(samples, frames);
//   const float level = peak.Peak();      // 1이 0 dBTP
class SoundTruePeak final {
public:
    void Process(const float* samples, uint32 frames) noexcept;

    // 여기서부터 다시 잰다. 앞 소리는 섞이지 않는다.
    void ClearPeak() noexcept {
        peak_ = 0.0f;
        settle_ = Taps - 1;
    }

    float Peak() const noexcept {
        return peak_;
    }

private:
    static constexpr uint32 Taps = 12;

    // 최근 표본을 두 번 이어 둔다. 어느 자리에서나 Taps개를 이어 읽는다.
    float history_[Taps * 2] = {};
    uint32 at_ = 0;
    // 사이 값에 잰 소리만 들 때까지 남은 표본 수다. 그동안은 표본만 본다.
    uint32 settle_ = Taps - 1;
    float peak_ = 0.0f;
};

} // namespace rocks::editor
