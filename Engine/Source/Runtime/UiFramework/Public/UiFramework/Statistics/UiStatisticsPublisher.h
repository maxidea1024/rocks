#pragma once

#include <UiCore/InvalidationReason.h>
#include <UiFramework/Statistics/UiFrameStatistics.h>

namespace rocks::ui {

class Application;
class DrawBatch;
class SurfaceRecorder;

// 창(호스트) 하나의 프레임 통계를 모아 Trace 카운터(표준 채널 "counter")로 낸다(Docs/Design/
// UiToolkit 53.10.4절). 호스트마다 하나씩 가진다. 카운터 값은 살아 있는 모든 호스트의 합이다: 앞에
// 낸 값과의 차이만 더하고, 소멸할 때 자기 몫을 뺀다. 이미 센 값을 읽을 뿐 할당하지 않는다.
//
// 사용 예(호스트의 프레임 끝, 그리기 묶음을 갱신한 뒤):
//   if (drawn) {
//       statistics_.PublishFrame(app_, surfaces_.Get(), batch_);
//   } else {
//       statistics_.PublishIdle();   // 최소화·실패·숨김 — 일의 수를 0으로 낸다
//   }
//
// 스레드: 게임 lane에서만 부른다(카운터 자체는 어느 스레드에서나 읽는다).
class ROCKS_UIFRAMEWORK_API UiStatisticsPublisher {
public:
    UiStatisticsPublisher() noexcept = default;
    ~UiStatisticsPublisher() noexcept;

    UiStatisticsPublisher(const UiStatisticsPublisher&) = delete;
    UiStatisticsPublisher& operator=(const UiStatisticsPublisher&) = delete;

    // 배치·표면 기록·그리기 캐시·묶음이 끝난 프레임의 값을 낸다. 무효화 수는 앞 PublishFrame 뒤
    // 들어온 것이다(사이에 쉰 프레임의 것도 든다). surfaces는 표면 기록기가 없는 호스트면 null이다.
    void PublishFrame(const Application& app, const SurfaceRecorder* surfaces,
                      const DrawBatch& batch) noexcept;
    // 그리지 않은 프레임이다. 프레임에 한 일의 수만 0으로 내고 가진 수는 둔다.
    void PublishIdle() noexcept;
    // 모든 값을 0으로 낸다(호스트를 숨기고 자원을 놓은 뒤). 다음 PublishFrame부터 다시 센다.
    void Withdraw() noexcept;

    // 마지막으로 낸 값이다.
    const UiFrameStatistics& Statistics() const noexcept {
        return published_;
    }

    // Trace 카운터 이름이다("ui.paint.calls" — 정적 수명, 널로 끝난다). 측정 보고도 이 이름을 쓴다.
    static const char* CounterName(UiStatistic statistic) noexcept;
    // 카운터의 지금 값이다(살아 있는 모든 호스트의 합 — 채널이 꺼져 있어도 센다).
    static int64 CounterValue(UiStatistic statistic) noexcept;

private:
    void Publish(const UiFrameStatistics& next) noexcept;

    UiFrameStatistics published_{};
    // 마지막 PublishFrame이 본 무효화 누계다.
    InvalidationCounts seen_{};
};

} // namespace rocks::ui
