#pragma once

#include <Base/Types.h>

// 도착 편차로 재생 지연을 정한다(Docs/Design/AudioSystem 3.69.5절 "목표 지연"). 묶음마다 상대 지연
// d = 도착 시각 − 칸 번호 × 20 ms를 최근 200개 들고, (d의 95번째 백분위 − 최솟값)을 20 ms 단위로
// 올림한 값에 20 ms를 더한다. 칸 번호가 시각이라서 말을 쉰 시간은 편차에 들어가지 않는다. 5초 넘게
// 쉬면 두 시계의 차이가 편차로 보이므로 표본을 새로 모은다(목표는 이어 쓴다).
//
// 사용 예:
//   VoiceDelayEstimator estimator;
//   estimator.Add(header.frame, arrivalNanoseconds);
//   const uint32 delay = estimator.TargetMilliseconds();
//
// 할당하지 않는다. 한 스레드만 쓴다.
namespace rocks::voicechat {

// 묶음이 모자라 편차를 모를 때의 값이다.
inline constexpr uint32 InitialVoiceDelayMilliseconds = 100;

class ROCKS_VOICECHAT_API VoiceDelayEstimator {
public:
    // 늦어서 버릴 묶음도 넣는다. 그래야 지연이 늘어난 것을 안다.
    void Add(uint16 frame, uint64 arrivalNanoseconds) noexcept;

    // 범위를 자르기 전의 목표 지연이다(20 ms의 배수).
    uint32 TargetMilliseconds() const noexcept {
        return target_;
    }

private:
    static constexpr uint32 HistorySize = 200;

    void Restart(uint16 frame, uint64 arrivalNanoseconds) noexcept;
    void Recompute() noexcept;

    int64 delays_[HistorySize] = {};
    uint32 count_ = 0;
    uint32 cursor_ = 0;
    // 마지막 묶음의 펼친 칸 번호와 상대 지연이다(번호 펼침의 기준).
    int64 lastFrame_ = 0;
    int64 lastDelay_ = 0;
    uint64 origin_ = 0;
    uint64 lastArrival_ = 0;
    uint32 target_ = InitialVoiceDelayMilliseconds;
};

} // namespace rocks::voicechat
