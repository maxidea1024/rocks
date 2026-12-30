#include <Graphics/PresentTimeline.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace present_timeline_tests_file {

using namespace rocks::graphics;

TEST(PresentTimeline_MatchesNumbersReportedLate) {
    PresentTimeline timeline;
    timeline.Presented(1, 1000);
    timeline.Presented(2, 0);
    timeline.Presented(3, 2000);
    // 앞의 두 번호는 건너뛰고 알려질 수 있다.
    CHECK(timeline.Displayed(3, 2600) == 600);
    CHECK(timeline.Displayed(1, 1900) == 900);
    // 생성 프레임은 입력 시각이 없다.
    CHECK(timeline.Displayed(2, 5000) == 0);
    // 같은 번호는 한 번만 답한다.
    CHECK(timeline.Displayed(3, 2600) == 0);
    // 모르는 번호다.
    CHECK(timeline.Displayed(4, 9000) == 0);
}

TEST(PresentTimeline_ForgetsNumbersPushedOut) {
    PresentTimeline timeline;
    for (uint32 number = 1; number <= PresentTimeline::Capacity + 1; ++number) {
        timeline.Presented(number, 100 * static_cast<uint64>(number));
    }

    CHECK(timeline.Displayed(1, 10'000) == 0);
    CHECK(timeline.Displayed(2, 10'000) == 9'800);
    CHECK(timeline.Displayed(PresentTimeline::Capacity + 1, 10'000) ==
          10'000 - 100 * (PresentTimeline::Capacity + 1));
}

TEST(PresentTimeline_CountsAcrossTheWrap) {
    PresentTimeline timeline;
    const uint32 last = 0xffffffffu;
    timeline.Presented(last, 100);
    timeline.Presented(last + 1u, 200);
    CHECK(timeline.Displayed(last, 150) == 50);
    CHECK(timeline.Displayed(0, 290) == 90);
}

TEST(PresentTimeline_RejectsTimesBeforeTheInputAndResets) {
    PresentTimeline timeline;
    timeline.Presented(5, 1000);
    CHECK(timeline.Displayed(5, 900) == 0);
    timeline.Presented(6, 1000);
    timeline.Reset();
    CHECK(timeline.Displayed(6, 1500) == 0);
}

} // namespace present_timeline_tests_file
