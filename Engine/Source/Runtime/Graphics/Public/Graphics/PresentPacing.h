#pragma once

#include <Base/Types.h>

namespace rocks::graphics {

// 프레임 생성의 표시 간격을 정한다(Docs/Design/Renderer 57.6절 FG3). 그린 프레임이 준비된 시각만
// 받아 다음 두 표시(생성 프레임, 그린 프레임) 사이의 간격을 낸다. 시계를 읽지 않으므로 시험이
// 시각을 준다.
//
// 식은 FidelityFX v1.1.4와 같다: 최근 10개 간격의 평균 ÷ 2 − 표준편차 × 0.1 − 0.1 ms, 음수면 0.
// 조금 짧게 잡아야 표시가 그리기를 붙잡아 프레임률을 낮추지 않는다.
//
// 사용 예:
//   PresentPacing pacing;
//   (void)pacing.NextInterval(readyTime, true);
//   for (생성 프레임, 그린 프레임) {
//       WaitUntil(pacing.TargetTime());
//       pacing.Presented(now);   // Present를 부르기 바로 앞의 시각
//       Present();
//   }
//
// 스레드: 표시 스레드 하나가 쓴다.
class ROCKS_GRAPHICS_API PresentPacing {
public:
    static constexpr uint32 SampleCount = 10;
    // 이보다 긴 간격은 끊긴 것으로 보고 평균을 비운다.
    static constexpr uint64 LongestInterval = 100'000'000;
    static constexpr uint64 SafetyMargin = 100'000;

    // readyTime은 표시 스레드가 이번 쌍의 GPU 완료를 본 시각(ns, 단조 시계)이다. 앞 쌍을 내보내는
    // 중에 끝났으면 그 표시가 끝난 뒤다(FidelityFX도 같다). 앞의 값보다 작으면 간격을 0으로 본다.
    // hasGenerated가 거짓이면 바로 내보낼 프레임이라 0을 돌려주고 평균을 비운다. 간격이
    // SampleCount개 모이기 전에도 0이다.
    uint64 NextInterval(uint64 readyTime, bool hasGenerated) noexcept;

    // 다음 표시를 내보낼 시각이다. 마지막 NextInterval이 0이면 0(바로 내보낸다)이다.
    uint64 TargetTime() const noexcept;

    // 표시 하나를 내보내기 바로 앞의 시각을 알린다. 다음 TargetTime의 기준이다. Present가 돌아온
    // 시각을 주면 안 된다. 그 비용이 간격마다 더해져, 여유(SafetyMargin)를 넘으면 표시가 그리기를
    // 늦추고 늦어진 간격이 다시 평균을 늘린다.
    void Presented(uint64 startTime) noexcept;

    // 평균과 앞 시각을 비운다(표시를 다시 시작할 때).
    void Reset() noexcept;

private:
    uint64 Measure(uint64 readyTime, bool hasGenerated) noexcept;

    double samples_[SampleCount] = {};
    uint32 next_ = 0;
    uint32 count_ = 0;
    uint64 previousTime_ = 0;
    bool hasPrevious_ = false;
    uint64 interval_ = 0;
    uint64 previousPresent_ = 0;
};

} // namespace rocks::graphics
