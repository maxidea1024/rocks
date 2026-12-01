#include "../Private/Common/RawMouseDelta.h"

#include <TestSupport/Test.h>

// 잠근 끌기 Raw Input 이동량 시험이다(Docs/Design/UiToolkit 23.5절): 상대 표본 그대로, 0 이동은
// 내지 않음, 절대 표본은 첫 표본이 기준이고 그 뒤 차이, Reset, 정규 절대 좌표 → 화면 픽셀.

using namespace rocks;
using namespace rocks::platform;

TEST(PlatformWindow_RawMouseDeltaPassesRelativeSamples) {
    RawMouseDelta delta;
    float dx = 0;
    float dy = 0;
    CHECK(delta.Feed(false, 3, -2, dx, dy) && dx == 3 && dy == -2);
    CHECK(!delta.Feed(false, 0, 0, dx, dy));
}

TEST(PlatformWindow_RawMouseDeltaDiffsAbsoluteSamples) {
    RawMouseDelta delta;
    float dx = 0;
    float dy = 0;
    // 첫 절대 표본은 기준만 정한다(잠근 직후 화면 위치만큼 튀지 않게).
    CHECK(!delta.Feed(true, 500, 300, dx, dy));
    CHECK(delta.Feed(true, 504, 299, dx, dy) && dx == 4 && dy == -1);
    CHECK(!delta.Feed(true, 504, 299, dx, dy));
    // Reset 뒤에는 다시 기준부터다.
    delta.Reset();
    CHECK(!delta.Feed(true, 10, 10, dx, dy));
    CHECK(delta.Feed(true, 12, 10, dx, dy) && dx == 2 && dy == 0);
}

TEST(PlatformWindow_RawMouseDeltaMapsNormalizedAbsoluteToScreen) {
    CHECK(RawMouseDelta::ToScreen(0, 0, 1920) == 0.0f);
    CHECK(RawMouseDelta::ToScreen(RawMouseDelta::AbsoluteRange, 0, 1920) == 1920.0f);
    // 가상 데스크톱은 원점이 음수일 수 있다.
    CHECK(RawMouseDelta::ToScreen(RawMouseDelta::AbsoluteRange / 2, -1920, 3840) > -1.0f);
}
